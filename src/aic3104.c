/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The codec core: init, shutdown and rate change sequences, and the
 * setters behind the mixer controls. Register numbers and bit meanings are
 * from SLAS510G section 10.6; see aic3104.h for the contract.
 */

#include <errno.h>
#include <string.h>

#include "aic3104.h"
#include "aic3104_reg.h"

/* The registers of the left and the right channel, by channel. */
static const uint8_t dac_vol_reg[2] = { AIC3104_DAC_VOL_L, AIC3104_DAC_VOL_R };
static const uint8_t pga_reg[2] = { AIC3104_ADC_PGA_L, AIC3104_ADC_PGA_R };
static const uint8_t hp_reg[2] = { AIC3104_HPLOUT, AIC3104_HPROUT };
static const uint8_t lop_reg[2] = { AIC3104_LEFT_LOP, AIC3104_RIGHT_LOP };
/* The MIC1 registers that hold the ADC power bit (SLAS510G Table 10-25). */
static const uint8_t adc_reg[2] = { AIC3104_MIC1LP_LADC, AIC3104_MIC1RP_RADC };
/* The routes of each DAC into the output mixers, left DAC first. */
static const uint8_t route_reg[4] = { AIC3104_DAC_L1_HPLOUT,
	AIC3104_DAC_R1_HPROUT, AIC3104_DAC_L1_LEFT_LOP,
	AIC3104_DAC_R1_RIGHT_LOP };

/* The MICBIAS voltage codes of register 25 (SLAS510G Table 10-31). */
static const uint8_t micbias_val[4] = { AIC3104_MICBIAS_OFF,
	AIC3104_MICBIAS_2V0, AIC3104_MICBIAS_2V5, AIC3104_MICBIAS_AVDD };

/* The value of a headphone driver register: level 0 dB, powered. */
static uint8_t
hp_val(bool on)
{
	return (
	    AIC3104_HP_HIZ | AIC3104_DRV_POWER | (on ? AIC3104_DRV_UNMUTE : 0));
}

/* The value of a line output driver register: level 0 dB, powered. */
static uint8_t
lop_val(bool on)
{
	return (AIC3104_DRV_POWER | (on ? AIC3104_DRV_UNMUTE : 0));
}

/* Registers 43 and 44 and registers 15 and 16 hold a value and a mute bit. */
static uint8_t
level_val(uint8_t level, bool on)
{
	return (level | (on ? 0 : AIC3104_DAC_VOL_MUTE));
}

/* The bits of register 94 that show every module this set-up needs. */
static uint8_t
expected_power(const struct aic3104 *a)
{
	uint8_t want = AIC3104_POWER_STATUS_LDAC | AIC3104_POWER_STATUS_RDAC;

	if (a->cfg.out_hp)
		want |= AIC3104_POWER_STATUS_HPLOUT |
		    AIC3104_POWER_STATUS_HPROUT;
	if (a->cfg.out_spk)
		want |= AIC3104_POWER_STATUS_LEFT_LOP |
		    AIC3104_POWER_STATUS_RIGHT_LOP;
	return (want);
}

/* The clock plan for the running clock set-up, at rate and word_bits. */
static int
make_plan(const struct aic3104 *a, uint32_t rate, uint8_t word_bits,
    struct aic3104_clk_plan *plan)
{
	struct aic3104_clk_req req;

	if (word_bits != 16 && word_bits != 32)
		return (EINVAL);
	req.rate = rate;
	req.src = a->cfg.clk_src;
	req.mclk_hz = a->cfg.mclk_hz;
	req.word_bits = word_bits;
	return (aic3104_clk_plan(&req, plan));
}

/*
 * Waits until register 94 shows the modules powered up (SLAS510G
 * section 10.6, Table 10-96). The datasheet gives no time, so the wait is
 * polled up to a limit of our own. Cache mode has no register to read.
 */
static int
wait_power(struct aic3104 *a)
{
	uint8_t want = expected_power(a);
	uint8_t v;
	uint32_t waited;
	int error;

	if (a->cfg.nohw)
		return (0);
	for (waited = 0;; waited += AIC3104_POWER_POLL_MS) {
		error = aic3104_reg_read(&a->rm, 0, AIC3104_POWER_STATUS, &v);
		if (error != 0)
			return (error);
		if ((v & want) == want)
			return (0);
		if (waited >= AIC3104_POWER_TIMEOUT_MS)
			break;
		aic3104_regmap_delay_ms(&a->rm, AIC3104_POWER_POLL_MS);
	}
	a->power_timeouts++;
	a->power_missing = (uint8_t)(want & ~v);
	return (ETIMEDOUT);
}

/*
 * Writes the registers of a clock plan in the order the plan lists them.
 * The data path register also routes each DAC from its own channel
 * (SLAS510G Table 10-13).
 */
static int
write_clock(struct aic3104 *a, const struct aic3104_clk_plan *plan)
{
	uint8_t val;
	int i, error;

	for (i = 0; i < AIC3104_CLK_NREGS; i++) {
		val = plan->reg[i];
		if (i == AIC3104_CLK_REG_DATAPATH)
			val |= AIC3104_DATAPATH_LDAC_LEFT |
			    AIC3104_DATAPATH_RDAC_RIGHT;
		error = aic3104_reg_write(&a->rm, 0, aic3104_clk_reg_addr[i],
		    val);
		if (error != 0)
			return (error);
	}
	if (plan->pll)
		aic3104_regmap_delay_ms(&a->rm, AIC3104_PLL_SETTLE_MS);
	return (0);
}

/* The word length of the serial interface (SLAS510G Table 10-15). */
static int
write_word_length(struct aic3104 *a, uint8_t word_bits)
{
	return (aic3104_reg_write(&a->rm, 0, AIC3104_SERIAL_B,
	    AIC3104_SERIAL_B_MODE_I2S |
		(word_bits == 32 ? AIC3104_SERIAL_B_WORD_32 :
				   AIC3104_SERIAL_B_WORD_16)));
}

/* Mutes or unmutes the DACs and the ADC PGAs, as the controls say. */
static int
write_mutes(struct aic3104 *a)
{
	int i, error;

	for (i = 0; i < 2; i++) {
		error = aic3104_reg_write(&a->rm, 0, dac_vol_reg[i],
		    level_val(a->state.dac_vol[i], a->state.dac_on[i]));
		if (error != 0)
			return (error);
	}
	for (i = 0; i < 2; i++) {
		error = aic3104_reg_write(&a->rm, 0, pga_reg[i],
		    level_val(a->state.pga_gain[i], a->state.mic_on[i]));
		if (error != 0)
			return (error);
	}
	return (0);
}

/*
 * Mutes the DACs and the ADC PGAs without changing their values. A failed
 * write does not stop the others, so shutdown mutes what it can; the first
 * error is returned.
 */
static int
mute_all(struct aic3104 *a)
{
	int i, error, first = 0;

	for (i = 0; i < 2; i++) {
		error = aic3104_reg_update(&a->rm, 0, dac_vol_reg[i],
		    AIC3104_DAC_VOL_MUTE, AIC3104_DAC_VOL_MUTE);
		if (first == 0)
			first = error;
	}
	for (i = 0; i < 2; i++) {
		error = aic3104_reg_update(&a->rm, 0, pga_reg[i],
		    AIC3104_ADC_PGA_MUTE, AIC3104_ADC_PGA_MUTE);
		if (first == 0)
			first = error;
	}
	return (first);
}

/*
 * Powers the ADCs, which read the microphones, on or off. Like mute_all(),
 * it tries both and returns the first error.
 */
static int
write_adc_power(struct aic3104 *a, bool on)
{
	int i, error, first = 0;

	for (i = 0; i < 2; i++) {
		error = aic3104_reg_update(&a->rm, 0, adc_reg[i],
		    AIC3104_MIC1_ADC_ON, on ? AIC3104_MIC1_ADC_ON : 0);
		if (first == 0)
			first = error;
	}
	return (first);
}

void
aic3104_attach(struct aic3104 *a, const struct aic3104_cfg *cfg,
    const struct aic3104_bus_ops *ops, void *arg)
{
	int i;

	memset(a, 0, sizeof(*a));
	a->cfg = *cfg;
	for (i = 0; i < 2; i++) {
		a->state.dac_vol[i] = AIC3104_DEFAULT_DAC_VOL;
		a->state.dac_on[i] = true;
		a->state.hp_on[i] = true;
		a->state.spk_on[i] = true;
		a->state.pga_gain[i] = AIC3104_DEFAULT_PGA_GAIN;
		a->state.mic_on[i] = true;
	}
	aic3104_regmap_init(&a->rm, ops, arg);
}

/*
 * Called by the mixer DLL once, when io-snd loads it. The first access
 * decides whether a codec is there (SLAS510G section 10.5.1: a missing
 * codec does not acknowledge its address). The software reset puts every
 * register at its reset value; the datasheet gives no wait after it, so
 * we wait 1 ms and read back a register whose reset value is known. That
 * is register 3, because registers 2 and 4 reset to other values
 * (SLAS510G Tables 10-8 to 10-10): a read of the wrong register, as with
 * a read skew the probe got wrong, fails here.
 */
int
aic3104_probe(struct aic3104 *a)
{
	uint8_t v;
	int error;

	if (!a->cfg.nohw) {
		error = aic3104_regmap_probe(&a->rm);
		if (error != 0)
			return (error);
	}
	error = aic3104_reg_write(&a->rm, 0, AIC3104_SOFT_RESET,
	    AIC3104_SOFT_RESET_EN);
	if (error != 0)
		return (error);
	aic3104_regmap_delay_ms(&a->rm, 1);
	if (a->cfg.nohw)
		return (0);
	error = aic3104_reg_read(&a->rm, 0, AIC3104_PLL_A, &v);
	if (error != 0)
		return (error);
	return (v == AIC3104_PLL_A_RESET ? 0 : EIO);
}

/*
 * Called by the mixer DLL once, when io-snd loads it, after
 * aic3104_probe(). The steps and their order are in docs/architecture.md.
 */
int
aic3104_init(struct aic3104 *a, uint32_t rate, uint8_t word_bits)
{
	struct aic3104_clk_plan plan;
	int i, error;

	a->rate = 0;
	error = make_plan(a, rate, word_bits, &plan);
	if (error != 0)
		return (error);

	/* The clocks, and which DAC plays which channel. */
	error = write_clock(a, &plan);
	if (error != 0)
		return (error);

	/*
	 * The serial interface. A master keeps BCLK and WCLK running while
	 * the converters are off, so the I2S driver always sees its clocks
	 * (SLAS510G Table 10-14).
	 */
	error = aic3104_reg_write(&a->rm, 0, AIC3104_SERIAL_A,
	    a->cfg.master ? AIC3104_SERIAL_A_BCLK_OUT |
		    AIC3104_SERIAL_A_WCLK_OUT | AIC3104_SERIAL_A_KEEP_CLK :
			    AIC3104_SERIAL_A_RESET);
	if (error != 0)
		return (error);
	error = write_word_length(a, word_bits);
	if (error != 0)
		return (error);
	error = aic3104_reg_write(&a->rm, 0, AIC3104_SERIAL_C,
	    AIC3104_SERIAL_C_RESET);
	if (error != 0)
		return (error);

	/*
	 * The headphone drivers drive HPLOUT and HPROUT single-ended, which
	 * works only through coupling capacitors, so they are set up as
	 * ac-coupled, and they power on after a delay and in steps, to soften
	 * the power-up (SLAS510G section 10.3.7, Tables 10-20 and 10-48).
	 */
	if (a->cfg.out_hp) {
		error = aic3104_reg_write(&a->rm, 0, AIC3104_HEADSET_B,
		    AIC3104_HEADSET_B_AC_COUPLED);
		if (error != 0)
			return (error);
		error = aic3104_reg_write(&a->rm, 0, AIC3104_POP,
		    AIC3104_POP_DELAY_100MS | AIC3104_POP_STEP_1MS);
		if (error != 0)
			return (error);
	}

	/*
	 * Each DAC goes to its headphone and line output at 0 dB. The DACs
	 * are still muted from the reset (SLAS510G Tables 10-49, 10-50), so
	 * powering the drivers makes no sound.
	 */
	for (i = 0; i < 4; i++) {
		error = aic3104_reg_write(&a->rm, 0, route_reg[i],
		    AIC3104_ROUTE_EN);
		if (error != 0)
			return (error);
	}
	if (a->cfg.out_hp) {
		for (i = 0; i < 2; i++) {
			error = aic3104_reg_write(&a->rm, 0, hp_reg[i],
			    hp_val(a->state.hp_on[i]));
			if (error != 0)
				return (error);
		}
	}
	if (a->cfg.out_spk) {
		for (i = 0; i < 2; i++) {
			error = aic3104_reg_write(&a->rm, 0, lop_reg[i],
			    lop_val(a->state.spk_on[i]));
			if (error != 0)
				return (error);
		}
	}

	error = aic3104_reg_write(&a->rm, 0, AIC3104_DAC_POWER,
	    AIC3104_DAC_POWER_LDAC | AIC3104_DAC_POWER_RDAC);
	if (error != 0)
		return (error);
	error = wait_power(a);
	if (error != 0)
		return (error);

	/*
	 * Capture: the bias for the microphones, both ADCs on from MIC1 as
	 * single-ended inputs at 0 dB (SLAS510G Tables 10-25 and 10-28).
	 */
	error = aic3104_reg_write(&a->rm, 0, AIC3104_MICBIAS,
	    micbias_val[a->cfg.micbias & 3]);
	if (error != 0)
		return (error);
	for (i = 0; i < 2; i++) {
		error = aic3104_reg_write(&a->rm, 0, adc_reg[i],
		    AIC3104_MIC1_LEVEL_0DB | AIC3104_MIC1_ADC_ON);
		if (error != 0)
			return (error);
	}
	for (i = 0; i < 2; i++) {
		error = aic3104_reg_write(&a->rm, 0, pga_reg[i],
		    level_val(a->state.pga_gain[i], a->state.mic_on[i]));
		if (error != 0)
			return (error);
	}

	/* The DAC volumes and mutes come last: the first sound can play. */
	for (i = 0; i < 2; i++) {
		error = aic3104_reg_write(&a->rm, 0, dac_vol_reg[i],
		    level_val(a->state.dac_vol[i], a->state.dac_on[i]));
		if (error != 0)
			return (error);
	}

	a->rate = rate;
	a->word_bits = word_bits;
	return (0);
}

/*
 * Called by the I2S driver's stream set-up through the mixer DLL, when the
 * rate or the sample format of a stream is not the running one. The
 * datasheet does not say whether the clocks may change while the
 * converters run, so they are stopped first, and the outputs and inputs are
 * muted while they are.
 */
int
aic3104_set_rate(struct aic3104 *a, uint32_t rate, uint8_t word_bits)
{
	struct aic3104_clk_plan plan;
	int error;

	error = make_plan(a, rate, word_bits, &plan);
	if (error != 0)
		return (error);
	if (a->rate == rate && a->word_bits == word_bits)
		return (0);

	a->rate = 0;
	error = mute_all(a);
	if (error != 0)
		return (error);
	error = aic3104_reg_write(&a->rm, 0, AIC3104_DAC_POWER,
	    AIC3104_DAC_POWER_RESET);
	if (error != 0)
		return (error);
	error = write_adc_power(a, false);
	if (error != 0)
		return (error);
	error = aic3104_reg_update(&a->rm, 0, AIC3104_PLL_A, AIC3104_PLL_A_EN,
	    0);
	if (error != 0)
		return (error);

	error = write_clock(a, &plan);
	if (error != 0)
		return (error);
	error = write_word_length(a, word_bits);
	if (error != 0)
		return (error);

	error = write_adc_power(a, true);
	if (error != 0)
		return (error);
	error = aic3104_reg_write(&a->rm, 0, AIC3104_DAC_POWER,
	    AIC3104_DAC_POWER_LDAC | AIC3104_DAC_POWER_RDAC);
	if (error != 0)
		return (error);
	error = wait_power(a);
	if (error != 0)
		return (error);
	error = write_mutes(a);
	if (error != 0)
		return (error);

	a->rate = rate;
	a->word_bits = word_bits;
	return (0);
}

/*
 * Called by the mixer DLL when io-snd unloads it, and after a failed
 * init. The outputs are muted before anything is powered down, and the
 * serial interface goes back to slave last, which makes a master release
 * BCLK and WCLK (SLAS510G Table 10-14). Every step is tried whatever
 * happened to the one before, so a codec that stopped answering costs one
 * failed transfer per register and no wait.
 */
void
aic3104_shutdown(struct aic3104 *a)
{
	int i;

	(void)mute_all(a);
	if (a->cfg.out_hp) {
		for (i = 0; i < 2; i++)
			(void)aic3104_reg_write(&a->rm, 0, hp_reg[i],
			    AIC3104_HP_RESET);
	}
	if (a->cfg.out_spk) {
		for (i = 0; i < 2; i++)
			(void)aic3104_reg_write(&a->rm, 0, lop_reg[i],
			    AIC3104_LOP_RESET);
	}
	(void)aic3104_reg_write(&a->rm, 0, AIC3104_DAC_POWER,
	    AIC3104_DAC_POWER_RESET);
	(void)write_adc_power(a, false);
	(void)aic3104_reg_write(&a->rm, 0, AIC3104_MICBIAS,
	    AIC3104_MICBIAS_OFF);
	(void)aic3104_reg_update(&a->rm, 0, AIC3104_PLL_A, AIC3104_PLL_A_EN, 0);
	(void)aic3104_reg_write(&a->rm, 0, AIC3104_SERIAL_A,
	    AIC3104_SERIAL_A_RESET);
	a->rate = 0;
}

/*
 * The setters are called by the mixer control callbacks, with the lock
 * held. This one writes the volume of both channels with their mute bits
 * as they are.
 */
int
aic3104_set_dac_vol(struct aic3104 *a, const uint8_t v[2])
{
	int i, error;

	if (v[0] > AIC3104_DAC_VOL_MAX || v[1] > AIC3104_DAC_VOL_MAX)
		return (EINVAL);
	for (i = 0; i < 2; i++) {
		error = aic3104_reg_write(&a->rm, 0, dac_vol_reg[i],
		    level_val(v[i], a->state.dac_on[i]));
		if (error != 0)
			return (error);
		a->state.dac_vol[i] = v[i];
	}
	return (0);
}

/* Mutes a DAC by its bit in register 43 or 44 (SLAS510G Table 10-49). */
int
aic3104_set_dac_on(struct aic3104 *a, const bool on[2])
{
	int i, error;

	for (i = 0; i < 2; i++) {
		error = aic3104_reg_write(&a->rm, 0, dac_vol_reg[i],
		    level_val(a->state.dac_vol[i], on[i]));
		if (error != 0)
			return (error);
		a->state.dac_on[i] = on[i];
	}
	return (0);
}

/* Mutes a headphone driver by D3 of its level register (Table 10-58). */
int
aic3104_set_hp_on(struct aic3104 *a, const bool on[2])
{
	int i, error;

	if (!a->cfg.out_hp)
		return (ENODEV);
	for (i = 0; i < 2; i++) {
		error = aic3104_reg_write(&a->rm, 0, hp_reg[i], hp_val(on[i]));
		if (error != 0)
			return (error);
		a->state.hp_on[i] = on[i];
	}
	return (0);
}

/* Mutes a line output driver by D3 of its level register (Table 10-88). */
int
aic3104_set_spk_on(struct aic3104 *a, const bool on[2])
{
	int i, error;

	if (!a->cfg.out_spk)
		return (ENODEV);
	for (i = 0; i < 2; i++) {
		error = aic3104_reg_write(&a->rm, 0, lop_reg[i],
		    lop_val(on[i]));
		if (error != 0)
			return (error);
		a->state.spk_on[i] = on[i];
	}
	return (0);
}

/* Sets the gain of the ADC PGAs (SLAS510G Tables 10-21 and 10-22). */
int
aic3104_set_pga(struct aic3104 *a, const uint8_t gain[2])
{
	int i, error;

	if (gain[0] > AIC3104_ADC_PGA_GAIN_MAX ||
	    gain[1] > AIC3104_ADC_PGA_GAIN_MAX)
		return (EINVAL);
	for (i = 0; i < 2; i++) {
		error = aic3104_reg_write(&a->rm, 0, pga_reg[i],
		    level_val(gain[i], a->state.mic_on[i]));
		if (error != 0)
			return (error);
		a->state.pga_gain[i] = gain[i];
	}
	return (0);
}

/* Mutes an ADC PGA by D7 of its register. */
int
aic3104_set_mic_on(struct aic3104 *a, const bool on[2])
{
	int i, error;

	for (i = 0; i < 2; i++) {
		error = aic3104_reg_write(&a->rm, 0, pga_reg[i],
		    level_val(a->state.pga_gain[i], on[i]));
		if (error != 0)
			return (error);
		a->state.mic_on[i] = on[i];
	}
	return (0);
}

/* Called by the stream capability callbacks, once per direction at load. */
bool
aic3104_rate_ok(const struct aic3104 *a, uint32_t rate)
{
	struct aic3104_clk_plan plan;

	if (a->cfg.clk_src == AIC3104_CLK_BCLK)
		return (make_plan(a, rate, 16, &plan) == 0 ||
		    make_plan(a, rate, 32, &plan) == 0);
	return (make_plan(a, rate, 32, &plan) == 0);
}

int
aic3104_dac_vol_from_ctl(long ctl, uint8_t *reg)
{
	if (ctl < 0 || ctl > AIC3104_DAC_VOL_MAX)
		return (EINVAL);
	*reg = (uint8_t)(AIC3104_DAC_VOL_MAX - ctl);
	return (0);
}

long
aic3104_dac_vol_to_ctl(uint8_t reg)
{
	return (AIC3104_DAC_VOL_MAX - (reg & AIC3104_DAC_VOL_MASK));
}

int
aic3104_pga_from_ctl(long ctl, uint8_t *reg)
{
	if (ctl < 0 || ctl > AIC3104_ADC_PGA_GAIN_MAX)
		return (EINVAL);
	*reg = (uint8_t)ctl;
	return (0);
}

long
aic3104_pga_to_ctl(uint8_t reg)
{
	return (reg & AIC3104_ADC_PGA_GAIN_MASK);
}

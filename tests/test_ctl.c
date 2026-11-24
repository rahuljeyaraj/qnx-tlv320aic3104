/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Tests for the values behind the six mixer controls: how a control value
 * maps to a register and back, the defaults, the edges of each range, and
 * that the control values change only when the registers did. The mixer
 * glue converts between the values io-snd passes and these, so the
 * mapping is tested here on the simulated codec.
 */

#include <errno.h>
#include <string.h>

#include "aic3104.h"
#include "aic3104_reg.h"
#include "aic3104_sim.h"
#include "t.h"

static struct sim_codec sim;
static struct aic3104 codec;

/* The three-line adapter from the bus ops to the simulated codec. */
static int
bus_write(void *arg, uint8_t reg, const uint8_t *buf, size_t len)
{
	(void)arg;
	return (sim_write(&sim, reg, buf, len));
}

static int
bus_read(void *arg, uint8_t reg, uint8_t *buf, size_t len)
{
	(void)arg;
	return (sim_read(&sim, reg, buf, len));
}

static void
bus_delay(void *arg, uint32_t ms)
{
	(void)arg;
	sim_delay_ms(&sim, ms);
}

static const struct aic3104_bus_ops ops = { bus_write, bus_read, bus_delay };

static void
setup(bool out_hp, bool out_spk)
{
	struct aic3104_cfg cfg;

	memset(&cfg, 0, sizeof(cfg));
	cfg.master = true;
	cfg.clk_src = AIC3104_CLK_MCLK;
	cfg.mclk_hz = 24576000;
	cfg.micbias = 2;
	cfg.out_hp = out_hp;
	cfg.out_spk = out_spk;
	sim_init(&sim);
	aic3104_attach(&codec, &cfg, &ops, NULL);
	T_EQ_U32(aic3104_probe(&codec), 0);
	T_EQ_U32(aic3104_init(&codec, 48000, 32), 0);
	sim_log_clear(&sim);
}

static void
test_defaults(void)
{
	setup(true, true);
	/* Master volume 87 on the control is 40 on the register: 20 dB down. */
	T_EQ_U32(codec.state.dac_vol[0], 40);
	T_EQ_U32(codec.state.dac_vol[1], 40);
	T_EQ_U32(aic3104_dac_vol_to_ctl(codec.state.dac_vol[0]), 87);
	T_EQ_U32(codec.state.pga_gain[0], 40);
	T_EQ_U32(aic3104_pga_to_ctl(codec.state.pga_gain[1]), 40);
	T_ASSERT(codec.state.dac_on[0] && codec.state.dac_on[1]);
	T_ASSERT(codec.state.hp_on[0] && codec.state.hp_on[1]);
	T_ASSERT(codec.state.spk_on[0] && codec.state.spk_on[1]);
	T_ASSERT(codec.state.mic_on[0] && codec.state.mic_on[1]);
	/* And the registers hold them. */
	T_EQ_U32(sim_peek(&sim, 0, 43), 0x28);
	T_EQ_U32(sim_peek(&sim, 0, 44), 0x28);
	T_EQ_U32(sim_peek(&sim, 0, 15), 0x28);
	T_EQ_U32(sim_peek(&sim, 0, 16), 0x28);
}

/* The dB ranges are the steps of the registers: 0.5 dB each. */
static void
test_ranges_are_in_half_dB_steps(void)
{
	T_EQ_U32(-AIC3104_DAC_VOL_DB_MIN, AIC3104_DAC_VOL_MAX * 50);
	T_EQ_U32(AIC3104_DAC_VOL_DB_MAX, 0);
	T_EQ_U32(AIC3104_PGA_DB_MIN, 0);
	T_EQ_U32(AIC3104_PGA_DB_MAX, AIC3104_ADC_PGA_GAIN_MAX * 50);
}

static void
test_dac_vol_mapping(void)
{
	uint8_t reg = 0xaa;
	long ctl;

	/* The control counts up from -63.5 dB, the register counts down. */
	T_EQ_U32(aic3104_dac_vol_from_ctl(0, &reg), 0);
	T_EQ_U32(reg, 127);
	T_EQ_U32(aic3104_dac_vol_from_ctl(127, &reg), 0);
	T_EQ_U32(reg, 0);
	T_EQ_U32(aic3104_dac_vol_from_ctl(87, &reg), 0);
	T_EQ_U32(reg, 40);
	T_EQ_U32(aic3104_dac_vol_to_ctl(0), 127);
	T_EQ_U32(aic3104_dac_vol_to_ctl(127), 0);
	T_EQ_U32(aic3104_dac_vol_to_ctl(40), 87);

	/* Out of range: refused, and the register value is left alone. */
	reg = 0xaa;
	T_EQ_U32(aic3104_dac_vol_from_ctl(-1, &reg), EINVAL);
	T_EQ_U32(aic3104_dac_vol_from_ctl(128, &reg), EINVAL);
	T_EQ_U32(reg, 0xaa);

	/* Every value comes back as it went. */
	for (ctl = 0; ctl <= 127; ctl++) {
		T_EQ_U32(aic3104_dac_vol_from_ctl(ctl, &reg), 0);
		if (!T_EQ_U32(aic3104_dac_vol_to_ctl(reg), ctl))
			break;
	}
}

static void
test_pga_mapping(void)
{
	uint8_t reg = 0xaa;
	long ctl;

	T_EQ_U32(aic3104_pga_from_ctl(0, &reg), 0);
	T_EQ_U32(reg, 0);
	T_EQ_U32(aic3104_pga_from_ctl(119, &reg), 0);
	T_EQ_U32(reg, 119);
	T_EQ_U32(aic3104_pga_to_ctl(119), 119);
	/* 120 to 127 are the same 59.5 dB on the chip: not offered. */
	reg = 0xaa;
	T_EQ_U32(aic3104_pga_from_ctl(120, &reg), EINVAL);
	T_EQ_U32(aic3104_pga_from_ctl(-1, &reg), EINVAL);
	T_EQ_U32(reg, 0xaa);
	for (ctl = 0; ctl <= 119; ctl++) {
		T_EQ_U32(aic3104_pga_from_ctl(ctl, &reg), 0);
		if (!T_EQ_U32(aic3104_pga_to_ctl(reg), ctl))
			break;
	}
}

static void
test_master_volume_and_switch(void)
{
	const uint8_t vol[2] = { 0, 127 };
	const bool mute[2] = { false, true };
	const uint8_t vol2[2] = { 5, 6 };

	setup(true, true);
	T_EQ_U32(aic3104_set_dac_vol(&codec, vol), 0);
	T_EQ_U32(sim_peek(&sim, 0, 43), 0x00); /* 0 dB */
	T_EQ_U32(sim_peek(&sim, 0, 44), 0x7f); /* -63.5 dB */
	T_EQ_U32(codec.state.dac_vol[0], 0);
	T_EQ_U32(codec.state.dac_vol[1], 127);

	/* Each channel has its own switch, and the volume stays. */
	T_EQ_U32(aic3104_set_dac_on(&codec, mute), 0);
	T_EQ_U32(sim_peek(&sim, 0, 43), 0x80);
	T_EQ_U32(sim_peek(&sim, 0, 44), 0x7f);
	T_ASSERT(!codec.state.dac_on[0] && codec.state.dac_on[1]);

	/* A volume change leaves a muted channel muted. */
	T_EQ_U32(aic3104_set_dac_vol(&codec, vol2), 0);
	T_EQ_U32(sim_peek(&sim, 0, 43), 0x85);
	T_EQ_U32(sim_peek(&sim, 0, 44), 0x06);
	T_EQ_U32(sim.count.reserved_writes, 0);
}

static void
test_headphone_and_speaker_switches(void)
{
	const bool hp[2] = { false, true };
	const bool spk[2] = { true, false };
	const bool all[2] = { true, true };

	setup(true, true);
	T_EQ_U32(aic3104_set_hp_on(&codec, hp), 0);
	T_EQ_U32(sim_peek(&sim, 0, 51), 0x05); /* muted, powered */
	T_EQ_U32(sim_peek(&sim, 0, 65), 0x0d);
	T_ASSERT(!codec.state.hp_on[0] && codec.state.hp_on[1]);
	T_EQ_U32(aic3104_set_spk_on(&codec, spk), 0);
	T_EQ_U32(sim_peek(&sim, 0, 86), 0x09);
	T_EQ_U32(sim_peek(&sim, 0, 93), 0x01);
	T_ASSERT(codec.state.spk_on[0] && !codec.state.spk_on[1]);
	/* Unmuting does not power down or up anything. */
	T_EQ_U32(aic3104_set_hp_on(&codec, all), 0);
	T_EQ_U32(aic3104_set_spk_on(&codec, all), 0);
	T_EQ_U32(sim_peek(&sim, 0, 51), 0x0d);
	T_EQ_U32(sim_peek(&sim, 0, 93), 0x09);
	T_EQ_U32(sim.count.reserved_writes, 0);
}

static void
test_mic_gain_and_switch(void)
{
	const uint8_t gain[2] = { 0, 119 };
	const bool mute[2] = { false, true };

	setup(true, true);
	T_EQ_U32(aic3104_set_pga(&codec, gain), 0);
	T_EQ_U32(sim_peek(&sim, 0, 15), 0x00);
	T_EQ_U32(sim_peek(&sim, 0, 16), 0x77);
	T_EQ_U32(aic3104_set_mic_on(&codec, mute), 0);
	T_EQ_U32(sim_peek(&sim, 0, 15), 0x80);
	T_EQ_U32(sim_peek(&sim, 0, 16), 0x77);
	T_ASSERT(!codec.state.mic_on[0] && codec.state.mic_on[1]);
	/* The gain of a muted channel keeps its value. */
	T_EQ_U32(codec.state.pga_gain[0], 0);
	T_EQ_U32(sim.count.reserved_writes, 0);
}

/* A value out of range is refused before anything is written. */
static void
test_out_of_range_changes_nothing(void)
{
	const uint8_t bad_vol[2] = { 1, 128 };
	const uint8_t bad_vol_left[2] = { 128, 1 };
	const uint8_t bad_gain[2] = { 120, 1 };
	const uint8_t bad_gain_right[2] = { 1, 120 };

	setup(true, true);
	T_EQ_U32(aic3104_set_dac_vol(&codec, bad_vol), EINVAL);
	T_EQ_U32(aic3104_set_dac_vol(&codec, bad_vol_left), EINVAL);
	T_EQ_U32(aic3104_set_pga(&codec, bad_gain), EINVAL);
	T_EQ_U32(aic3104_set_pga(&codec, bad_gain_right), EINVAL);
	T_EQ_U32(sim.count.xfers, 0);
	T_EQ_U32(codec.state.dac_vol[0], 40);
	T_EQ_U32(codec.state.pga_gain[1], 40);
}

/* The state follows the registers: a channel that was not written is as it was.
 */
static void
test_state_unchanged_on_a_bus_error(void)
{
	const uint8_t vol[2] = { 1, 2 };
	const bool off[2] = { false, false };

	setup(true, true);
	sim_nack_reg(&sim, AIC3104_DAC_VOL_L);
	T_EQ_U32(aic3104_set_dac_vol(&codec, vol), EIO);
	T_EQ_U32(codec.state.dac_vol[0], 40);
	T_EQ_U32(codec.state.dac_vol[1], 40);
	T_EQ_U32(sim_peek(&sim, 0, 43), 0x28);

	/* The right channel fails: the left one was written and is kept. */
	sim_nack_clear(&sim);
	sim_nack_reg(&sim, AIC3104_DAC_VOL_R);
	T_EQ_U32(aic3104_set_dac_vol(&codec, vol), EIO);
	T_EQ_U32(codec.state.dac_vol[0], 1);
	T_EQ_U32(codec.state.dac_vol[1], 40);
	T_EQ_U32(sim_peek(&sim, 0, 43), 0x01);
	T_EQ_U32(sim_peek(&sim, 0, 44), 0x28);

	sim_nack_clear(&sim);
	sim_nack_all(&sim, true);
	T_EQ_U32(aic3104_set_dac_on(&codec, off), EIO);
	T_EQ_U32(aic3104_set_hp_on(&codec, off), EIO);
	T_EQ_U32(aic3104_set_spk_on(&codec, off), EIO);
	T_EQ_U32(aic3104_set_pga(&codec, vol), EIO);
	T_EQ_U32(aic3104_set_mic_on(&codec, off), EIO);
	T_ASSERT(codec.state.dac_on[0] && codec.state.dac_on[1]);
	T_ASSERT(codec.state.hp_on[0] && codec.state.hp_on[1]);
	T_ASSERT(codec.state.spk_on[0] && codec.state.spk_on[1]);
	T_ASSERT(codec.state.mic_on[0] && codec.state.mic_on[1]);
	T_EQ_U32(codec.state.pga_gain[0], 40);

	/* When the codec answers again, the same call works. */
	sim_nack_clear(&sim);
	T_EQ_U32(aic3104_set_dac_vol(&codec, vol), 0);
	T_EQ_U32(codec.state.dac_vol[1], 2);
	T_EQ_U32(sim_peek(&sim, 0, 44), 0x02);
}

/* output=headphone and output=speaker: the other driver is never touched. */
static void
test_output_variants(void)
{
	const bool off[2] = { false, false };

	setup(true, false);
	T_EQ_U32(aic3104_set_spk_on(&codec, off), ENODEV);
	T_EQ_U32(sim.count.xfers, 0);
	T_ASSERT(codec.state.spk_on[0]);
	T_EQ_U32(aic3104_set_hp_on(&codec, off), 0);
	T_EQ_U32(sim_peek(&sim, 0, 51), 0x05);

	setup(false, true);
	T_EQ_U32(aic3104_set_hp_on(&codec, off), ENODEV);
	T_EQ_U32(sim.count.xfers, 0);
	T_ASSERT(codec.state.hp_on[1]);
	T_EQ_U32(aic3104_set_spk_on(&codec, off), 0);
	T_EQ_U32(sim_peek(&sim, 0, 93), 0x01);
}

static const struct t_case cases[] = {
	T_CASE(test_defaults),
	T_CASE(test_ranges_are_in_half_dB_steps),
	T_CASE(test_dac_vol_mapping),
	T_CASE(test_pga_mapping),
	T_CASE(test_master_volume_and_switch),
	T_CASE(test_headphone_and_speaker_switches),
	T_CASE(test_mic_gain_and_switch),
	T_CASE(test_out_of_range_changes_nothing),
	T_CASE(test_state_unchanged_on_a_bus_error),
	T_CASE(test_output_variants),
};

int
main(void)
{
	return (t_main(cases, T_NCASES(cases)));
}

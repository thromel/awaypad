// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "laptopinput.h"

#include <cstdio>
#include <cstdlib>
#include <limits>

static void check(bool ok, const char *description)
{
	if(!ok)
	{
		std::fprintf(stderr, "Laptop input test failed: %s\n", description);
		std::exit(EXIT_FAILURE);
	}
}

int main()
{
	using Button = ControllerButtonExt;
	const QMap<Qt::Key, int> keys = {
		{Qt::Key_W, CHIAKI_CONTROLLER_BUTTON_BOX},
		{Qt::Key_Return, CHIAKI_CONTROLLER_BUTTON_CROSS},
		{Qt::Key_Shift, CHIAKI_CONTROLLER_BUTTON_TOUCHPAD},
		{Qt::Key_1, CHIAKI_CONTROLLER_ANALOG_BUTTON_L2},
		{Qt::Key_4, CHIAKI_CONTROLLER_ANALOG_BUTTON_R2},
		{Qt::Key_BracketLeft, int(Button::ANALOG_STICK_LEFT_X_DOWN)},
		{Qt::Key_BracketRight, int(Button::ANALOG_STICK_LEFT_X_UP)},
		{Qt::Key_Insert, int(Button::ANALOG_STICK_LEFT_Y_UP)}
	};

	LaptopInput input;
	const auto &state = input.state();
	auto idle = [&] {
		ChiakiControllerState expected;
		chiaki_controller_state_set_idle(&expected);
		auto actual = state;
		return chiaki_controller_state_equals(&actual, &expected);
	};

	input.configure(keys, 0, 100);
	check(!input.laptopEnabled() && !input.pointerEnabled() && idle(), "original profile");
	check(!input.key(Qt::Key_A, true), "unbound key");
	input.key(Qt::Key_W, true);
	input.key(Qt::Key_Shift, true);
	check(state.buttons == (CHIAKI_CONTROLLER_BUTTON_BOX | CHIAKI_CONTROLLER_BUTTON_TOUCHPAD),
			"custom keys, including Shift");
	input.key(Qt::Key_BracketLeft, true);
	input.key(Qt::Key_Insert, true);
	check(state.left_x == -32767 && state.left_y == -32767, "original diagonal");
	input.key(Qt::Key_BracketRight, true);
	check(state.left_x == 0, "opposed directions cancel");
	input.key(Qt::Key_BracketLeft, false);
	check(state.left_x == 32767, "remaining custom direction survives release");

	input.configure(keys, 1, 100);
	check(input.laptopEnabled() && !input.pointerEnabled() && idle(), "switch clears held keys");
	check(!input.pointer({10, 20}, 0) && !input.pointer({20, 20}, 10), "pointer camera disabled");
	input.key(Qt::Key_W, true);
	check(!state.buttons && state.left_y == -32767, "laptop profile overrides W");
	check(!input.key(Qt::Key_W, false, true) && !input.key(Qt::Key_W, true, true)
			&& !input.key(Qt::Key_W, true) && state.left_y == -32767, "repeat ignored");
	input.key(Qt::Key_S, true);
	check(!state.left_y, "W and S cancel");
	input.key(Qt::Key_S, false);
	check(state.left_y == -32767, "W remains held");
	input.key(Qt::Key_A, true);
	check(state.left_x == -23170 && state.left_y == -23170, "normalized laptop diagonal");
	input.key(Qt::Key_W, false);
	input.key(Qt::Key_D, true);
	check(!state.left_x, "A and D cancel");
	input.key(Qt::Key_D, false);
	check(state.left_x == -32767, "A restored");
	input.key(Qt::Key_BracketLeft, true);
	input.key(Qt::Key_A, false);
	check(state.left_x == -32767, "second key bound to same action stays held");
	input.key(Qt::Key_I, true);
	input.key(Qt::Key_L, true);
	check(state.right_x == 23170 && state.right_y == -23170, "independent diagonal camera");
	input.key(Qt::Key_Shift, true);
	check(!state.buttons && state.left_x == -16384 && state.right_y == -11585, "Shift fine mode");
	input.key(Qt::Key_Shift, false);
	input.key(Qt::Key_Return, true);
	input.key(Qt::Key_1, true);
	input.key(Qt::Key_4, true);
	check(state.buttons == CHIAKI_CONTROLLER_BUTTON_CROSS && state.l2_state == 255
			&& state.r2_state == 255 && state.right_x == 23170, "buttons and both triggers during movement");
	input.key(Qt::Key_4, false);
	check(!state.r2_state && state.l2_state == 255, "independent trigger release");
	input.reset();
	check(idle() && !input.key(Qt::Key_W, false), "focus loss releases held input");

	input.configure(keys, 2, 100);
	check(input.pointerEnabled() && !input.pointer({30, 40}, 0) && idle(), "first movement seeds position");
	check(input.pointer({36, 40}, 10) && state.right_x == 16384 && !state.right_y,
			"relative pointer movement");
	input.key(Qt::Key_Shift, true);
	check(state.right_x == 8192, "Shift fine pointer control");
	input.key(Qt::Key_J, true);
	check(state.right_x == -16384, "keyboard camera takes priority");
	check(!input.centerPointer() && state.right_x == -16384, "pointer timeout keeps keyboard camera");
	input.key(Qt::Key_J, false);
	input.key(Qt::Key_Shift, false);
	check(idle() && !input.pointer({950, 300}, 20), "no jump on pointer re-entry");
	input.pointer({950, 294}, 30);
	check(state.right_y == -16384 && !state.right_x, "pointer up");
	input.pointer({2000, 1344}, 40);
	check(state.right_x == 23170 && state.right_y == 23170, "large pointer motion bounded");
	input.key(Qt::Key_D, true);
	check(input.centerPointer() && !state.right_x && !state.right_y && state.left_x == 32767,
			"timeout releases only pointer");
	input.pointer({0, 0}, 100);
	input.pointer({12, 0}, 120);
	check(state.right_x == 16384, "same velocity at half the event rate");
	input.pointer({140, 25}, 120 + LaptopInput::PointerTimeoutMs);
	check(!state.right_x && !state.right_y, "stale delta discarded if timer was delayed");
	input.reset();
	check(!input.pointer({300, 900}, 200) && idle(), "focus loss clears pointer reference");

	for(int sensitivity : {-5, 25, 100, 200, 400})
	{
		input.configure(keys, 2, sensitivity);
		input.pointer({0, 0}, 0);
		input.pointer({6, 0}, 10);
		check(state.right_x == (sensitivity <= 25 ? 4096 : sensitivity == 100 ? 16384 : 32767),
				"sensitivity limits");
	}
	input.configure(keys, 0, 100);
	input.key(Qt::Key_W, true);
	check(state.buttons == CHIAKI_CONTROLLER_BUTTON_BOX && !state.left_y, "original custom map restored");

	QPointF pos;
	check(LaptopInput::touchPosition({-2, 500}, 100, 200, pos) && pos == QPointF(0, 1),
			"touch clamped outside window");
	check(LaptopInput::touchPosition({25, 150}, 100, 200, pos) && pos == QPointF(0.25, 0.75),
			"touch normalized");
	check(!LaptopInput::touchPosition({}, 0, 1, pos) && !LaptopInput::touchPosition({}, 1, 0, pos)
			&& !LaptopInput::touchPosition({std::numeric_limits<double>::quiet_NaN(), 0}, 1, 1, pos),
			"invalid touch geometry ignored");
	return EXIT_SUCCESS;
}

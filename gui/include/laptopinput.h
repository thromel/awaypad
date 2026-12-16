// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_LAPTOPINPUT_H
#define CHIAKI_LAPTOPINPUT_H

#include "settings.h"

#include <QPointF>
#include <QSet>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

// Shared by the stream and the offline input preview. All calls are local to
// the owning window. The caller restarts a single-shot timer on pointer motion.
class LaptopInput
{
	public:
		static constexpr int PointerTimeoutMs = 45;

		LaptopInput() { reset(); }

		void configure(const QMap<Qt::Key, int> &keys, int profile, int sensitivity)
		{
			reset();
			mapping = keys;
			laptop = profile == 1 || profile == 2;
			pointer_camera = profile == 2;
			pointer_gain = std::clamp(sensitivity, 25, 200) / 100.0;
			if(!laptop)
				return;

			// Override just the preset keys in a private copy of the saved map.
			using Button = ControllerButtonExt;
			mapping[Qt::Key_W] = int(Button::ANALOG_STICK_LEFT_Y_UP);
			mapping[Qt::Key_A] = int(Button::ANALOG_STICK_LEFT_X_DOWN);
			mapping[Qt::Key_S] = int(Button::ANALOG_STICK_LEFT_Y_DOWN);
			mapping[Qt::Key_D] = int(Button::ANALOG_STICK_LEFT_X_UP);
			mapping[Qt::Key_I] = int(Button::ANALOG_STICK_RIGHT_Y_UP);
			mapping[Qt::Key_J] = int(Button::ANALOG_STICK_RIGHT_X_DOWN);
			mapping[Qt::Key_K] = int(Button::ANALOG_STICK_RIGHT_Y_DOWN);
			mapping[Qt::Key_L] = int(Button::ANALOG_STICK_RIGHT_X_UP);
			mapping[Qt::Key_Shift] = 0;
		}

		bool laptopEnabled() const { return laptop; }
		bool pointerEnabled() const { return pointer_camera; }
		const ChiakiControllerState &state() const { return output; }

		void reset()
		{
			held.clear();
			actions = 0;
			last_time = -1;
			camera = {};
			chiaki_controller_state_set_idle(&output);
		}

		bool key(int qtKey, bool pressed, bool autoRepeat = false)
		{
			const auto code = Qt::Key(qtKey);
			if(autoRepeat || !mapping.contains(code) || held.contains(code) == pressed)
				return false;

			if(pressed)
				held.insert(code);
			else
				held.remove(code);

			// More than one key can map to the same action. Rebuild from the
			// held keys so releasing one never cancels another.
			actions = 0;
			for(auto held_key : std::as_const(held))
				actions |= mapping.value(held_key);
			output.buttons = actions & ((1u << CHIAKI_CONTROLLER_BUTTONS_COUNT) - 1);
			output.l2_state = actions & CHIAKI_CONTROLLER_ANALOG_BUTTON_L2 ? 0xff : 0;
			output.r2_state = actions & CHIAKI_CONTROLLER_ANALOG_BUTTON_R2 ? 0xff : 0;
			updateSticks();
			return true;
		}

		bool pointer(QPointF position, qint64 timeMs = -1)
		{
			if(!pointer_camera)
				return false;
			if(!std::isfinite(position.x()) || !std::isfinite(position.y()))
				return centerPointer();
			if(timeMs < 0)
			{
				using namespace std::chrono;
				timeMs = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
			}

			const auto previous_time = last_time;
			const auto delta = position - last_position;
			last_position = position;
			last_time = timeMs;
			if(previous_time < 0 || timeMs < previous_time || timeMs - previous_time >= PointerTimeoutMs)
				return setCamera({});

			// At 100%, 1200 logical pixels/s is full deflection. Integrate
			// samples closer than 8 ms so faster mice don't feel slower.
			const auto elapsed = std::max<qint64>(1, timeMs - previous_time);
			const auto interval = std::max<qint64>(8, elapsed);
			return setCamera(camera * (1.0 - double(elapsed) / interval)
					+ delta * (pointer_gain / (1.2 * interval)));
		}

		static bool touchPosition(QPointF position, qreal width, qreal height, QPointF &normalized)
		{
			if(!(width > 0 && height > 0) || !std::isfinite(position.x()) || !std::isfinite(position.y()))
				return false;
			normalized = {std::clamp(position.x() / width, qreal(0), qreal(1)),
					std::clamp(position.y() / height, qreal(0), qreal(1))};
			return true;
		}

		bool centerPointer()
		{
			last_time = -1;
			return setCamera({});
		}

	private:
		QMap<Qt::Key, int> mapping;
		QSet<Qt::Key> held;
		uint32_t actions = 0;
		bool laptop = false;
		bool pointer_camera = false;
		double pointer_gain = 1;
		QPointF last_position;
		qint64 last_time = -1;
		QPointF camera;
		ChiakiControllerState output = {};

		static QPointF bounded(QPointF value)
		{
			const auto length = std::hypot(value.x(), value.y());
			if(!std::isfinite(length))
				return {};
			return length > 1 ? value / length : value;
		}

		bool setCamera(QPointF value)
		{
			const auto old_x = output.right_x;
			const auto old_y = output.right_y;
			camera = bounded(value);
			updateSticks();
			return old_x != output.right_x || old_y != output.right_y;
		}

		void updateSticks()
		{
			using Button = ControllerButtonExt;
			const auto axis = [this](Button positive, Button negative) {
				return int(bool(actions & int(positive))) - int(bool(actions & int(negative)));
			};
			QPointF left(axis(Button::ANALOG_STICK_LEFT_X_UP, Button::ANALOG_STICK_LEFT_X_DOWN),
					axis(Button::ANALOG_STICK_LEFT_Y_DOWN, Button::ANALOG_STICK_LEFT_Y_UP));
			QPointF right(axis(Button::ANALOG_STICK_RIGHT_X_UP, Button::ANALOG_STICK_RIGHT_X_DOWN),
					axis(Button::ANALOG_STICK_RIGHT_Y_DOWN, Button::ANALOG_STICK_RIGHT_Y_UP));
			if(laptop)
			{
				left = bounded(left);
				right = right.isNull() ? camera : bounded(right);
			}
			const int scale = laptop && held.contains(Qt::Key_Shift) ? 0x4000 : 0x7fff;
			output.left_x = qRound(left.x() * scale);
			output.left_y = qRound(left.y() * scale);
			output.right_x = qRound(right.x() * scale);
			output.right_y = qRound(right.y() * scale);
		}
};

#endif // CHIAKI_LAPTOPINPUT_H

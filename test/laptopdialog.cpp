// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "laptopdialog.h"
#include "laptopinput.h"
#include "framediagnostics.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>
#include <cstdlib>

// Link this executable without settings.cpp. Even constructing production
// Settings would load and migrate native profiles. Every store here is an
// explicit temporary INI file, including the two unused auxiliary stores.
Settings::Settings(const QString &root, QObject *parent)
    : QObject(parent), settings(root + "/test.ini", QSettings::IniFormat),
      default_settings(root + "/defaults.ini", QSettings::IniFormat),
      placebo_settings(root + "/renderer.ini", QSettings::IniFormat)
{}

int Settings::GetLaptopProfile() const { return settings.value("profile", 0).toInt(); }
void Settings::SetLaptopProfile(int n) { settings.setValue("profile", n); }
int Settings::GetLaptopSensitivity() const { return settings.value("gain", 100).toInt(); }
void Settings::SetLaptopSensitivity(int n) { settings.setValue("gain", n); }
bool Settings::GetFrameDiagnosticsEnabled() const { return settings.value("record", false).toBool(); }
void Settings::SetFrameDiagnosticsEnabled(bool on) { settings.setValue("record", on); }
bool Settings::GetGapPredictionEnabled() const { return settings.value("predict", true).toBool(); }
void Settings::SetGapPredictionEnabled(bool on) { settings.setValue("predict", on); }
void Settings::Sync() { settings.sync(); }

QMap<int, Qt::Key> Settings::DefaultControllerMapping()
{
    return {{CHIAKI_CONTROLLER_BUTTON_CROSS, Qt::Key_Return},
            {CHIAKI_CONTROLLER_BUTTON_PS, Qt::Key_Escape},
            {CHIAKI_CONTROLLER_BUTTON_BOX, Qt::Key_Backslash},
            {CHIAKI_CONTROLLER_ANALOG_BUTTON_L2, Qt::Key_1}};
}

QString Settings::GetChiakiControllerButtonName(int button)
{
    return QStringLiteral("Action %1").arg(button);
}

void Settings::SetControllerButtonMapping(int button, Qt::Key key)
{
    settings.setValue("keymap/" + QString::number(button), int(key));
}

QMap<Qt::Key, int> Settings::GetControllerMappingForDecoding()
{
    QMap<Qt::Key, int> result;
    const auto defaults = DefaultControllerMapping();
    for (auto it = defaults.cbegin(); it != defaults.cend(); ++it) {
        const auto key = settings.value("keymap/" + QString::number(it.key()), int(it.value()));
        result[Qt::Key(key.toInt())] = it.key();
    }
    return result;
}

static void check(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "Laptop dialog test failed: %s\n", what);
        std::exit(EXIT_FAILURE);
    }
}

template<class T>
static T *child(QWidget &parent, const QString &name = {})
{
    auto *widget = parent.findChild<T *>(name);
    check(widget, "expected dialog control");
    return widget;
}

static void key(QWidget *widget, int code, bool down)
{
    QKeyEvent event(down ? QEvent::KeyPress : QEvent::KeyRelease, code, Qt::NoModifier);
    QApplication::sendEvent(widget, &event);
}

static void pointer(QWidget *widget, int x, Qt::MouseButtons buttons = Qt::NoButton)
{
    const QPointF p(x, widget->height() / 2);
    QMouseEvent event(QEvent::MouseMove, p, p, Qt::NoButton, buttons, Qt::NoModifier);
    QApplication::sendEvent(widget, &event);
}

// Compare renders from the same widget in the same process. This checks the
// actual painted controls without depending on a font, colour, or golden file.
static QImage render(QWidget *widget)
{
    QImage image(widget->size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    widget->render(&image);
    return image;
}

static void exercisePreview(LaptopDialog &dialog)
{
    auto *preview = child<QWidget>(dialog, "stickPreview");
    auto *profile = child<QComboBox>(dialog, "laptopProfile");
    auto *gain = child<QSlider>(dialog, "laptopSensitivity");
    dialog.show();
    QApplication::processEvents();
    preview->setFocus();
    check(preview->hasFocus(), "preview focus");
    check(profile->currentIndex() == 1 && !gain->isEnabled(), "offline default keyboard profile");

    const QImage idle = render(preview);
    for (int code : {Qt::Key_W, Qt::Key_A, Qt::Key_S, Qt::Key_D,
                     Qt::Key_I, Qt::Key_J, Qt::Key_K, Qt::Key_L}) {
        key(preview, code, true);
        const QImage full = render(preview);
        key(preview, Qt::Key_Shift, true);
        const QImage fine = render(preview);
        check(full != idle && fine != idle && fine != full, "movement and Shift precision");
        key(preview, Qt::Key_Shift, false);
        check(render(preview) == full, "Shift release restores movement");
        key(preview, code, false);
        check(render(preview) == idle, "direction release centers preview");
    }
    for (int code : {Qt::Key_Return, Qt::Key_Escape, Qt::Key_1}) {
        key(preview, code, true);
        check(dialog.isVisible() && render(preview) != idle, "button preview owns dialog shortcuts");
        key(preview, code, false);
        check(render(preview) == idle, "button preview released");
    }

    key(preview, Qt::Key_A, true);
    key(preview, Qt::Key_Tab, true);
    check(!preview->hasFocus(), "Tab can leave preview");
    preview->setFocus();
    check(render(preview) == idle, "focus loss clears held key");
    pointer(preview, 50);
    pointer(preview, 150);
    check(render(preview) == idle, "pointer disabled in keyboard mode");

    profile->setCurrentIndex(2);
    gain->setValue(175);
    check(gain->isEnabled() && gain->minimum() == 25 && gain->maximum() == 200, "pointer sensitivity");
    QApplication::processEvents();
    profile->setFocus();
    const QImage unfocused = render(preview);
    pointer(preview, 50);
    pointer(preview, 150);
    check(!preview->hasFocus() && render(preview) == unfocused, "inactive preview ignores pointer");
    preview->setFocus();
    const QImage centered = render(preview);
    pointer(preview, 50, Qt::LeftButton);
    pointer(preview, 150, Qt::LeftButton);
    check(render(preview) == centered, "drag is reserved for touchpad");
    pointer(preview, 50);
    pointer(preview, 150);
    check(render(preview) != centered, "pointer drives camera");
    QEventLoop wait;
    QTimer::singleShot(3 * LaptopInput::PointerTimeoutMs, &wait, &QEventLoop::quit);
    wait.exec();
    check(render(preview) == centered, "pointer timeout recenters camera");
    pointer(preview, 150);
    pointer(preview, 50);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(preview, &leave);
    check(render(preview) == centered, "leaving preview recenters camera");

    auto *buttons = child<QDialogButtonBox>(dialog);
    check(!buttons->button(QDialogButtonBox::Save), "disposable preview cannot save");
    buttons->button(QDialogButtonBox::Close)->click();
}

int main(int argc, char **argv)
{
    QTemporaryDir temp;
    check(temp.isValid(), "temporary settings directory");
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("HOME", temp.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", temp.path().toUtf8());
    qputenv("XDG_CACHE_HOME", temp.path().toUtf8());
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    check(app.platformName() == "offscreen", "test requires the offscreen Qt platform");

    LaptopDialog preview(nullptr);
    exercisePreview(preview);

    Settings settings(temp.path());
    settings.SetControllerButtonMapping(CHIAKI_CONTROLLER_BUTTON_BOX, Qt::Key_W);
    settings.Sync();
    const auto saved = settings.GetControllerMappingForDecoding();
    for (bool save : {false, true}) {
        LaptopDialog dialog(&settings);
        dialog.show();
        QApplication::processEvents();
        auto *profile = child<QComboBox>(dialog, "laptopProfile");
        auto *gain = child<QSlider>(dialog, "laptopSensitivity");
        check(profile->currentIndex() == 0 && gain->value() == 100, "original settings");
        auto *stick = child<QWidget>(dialog, "stickPreview");
        // In the custom profile W changes the button label, while the preset
        // moves the left stick. Switch both ways without closing the dialog.
        for (int index : {2, 0, 2}) {
            profile->setCurrentIndex(index);
            QApplication::processEvents();
            stick->setFocus();
            const auto idle = render(stick);
            key(stick, Qt::Key_W, true);
            const auto pressed = render(stick);
            const QRect center(0, idle.height() / 4, idle.width() / 2, idle.height() / 2);
            check(pressed != idle && (pressed.copy(center) != idle.copy(center)) == (index == 2),
                  "W switches between saved action and movement");
            key(stick, Qt::Key_W, false);
        }
        gain->setValue(175);
        bool conflict = false;
        for (auto *label : dialog.findChildren<QLabel *>())
            conflict |= label->text().contains(Settings::GetChiakiControllerButtonName(CHIAKI_CONTROLLER_BUTTON_BOX));
        check(conflict, "custom W binding conflict displayed");
        check(settings.GetLaptopProfile() == 0 && settings.GetLaptopSensitivity() == 100, "pending edits are local");
        auto *buttons = child<QDialogButtonBox>(dialog);
        buttons->button(save ? QDialogButtonBox::Save : QDialogButtonBox::Cancel)->click();
        check(dialog.result() == (save ? QDialog::Accepted : QDialog::Rejected), "dialog result");
        Settings reopened(temp.path());
        check(reopened.GetLaptopProfile() == (save ? 2 : 0)
              && reopened.GetLaptopSensitivity() == (save ? 175 : 100), "save and cancel semantics");
        check(reopened.GetControllerMappingForDecoding() == saved, "preserved custom mapping");
    }
#ifdef Q_OS_MACOS
    auto trace = std::make_shared<FrameDiagnostics>();
    auto ticket = trace->begin({}, 1000, 2000);
    ticket.submitted(2100);
    ticket.completed(2200);
    ticket.presented(3000);
    LaptopDialog diagnostics(&settings, true, trace);
    auto *tabs = child<QTabWidget>(diagnostics);
    check(tabs->currentIndex() == 1, "direct diagnostics tab");
    check(child<QPushButton>(*tabs->currentWidget())->isEnabled(), "sample enables export");
    const auto switches = tabs->currentWidget()->findChildren<QCheckBox *>();
    check(switches.size() == 2, "diagnostic switches");
    for (auto *box : switches)
        box->toggle();
    check(!settings.GetFrameDiagnosticsEnabled() && settings.GetGapPredictionEnabled(), "diagnostic edits pending");
    child<QDialogButtonBox>(diagnostics)->button(QDialogButtonBox::Save)->click();
    check(settings.GetFrameDiagnosticsEnabled() && !settings.GetGapPredictionEnabled(), "diagnostic options saved");
    check(settings.GetLaptopProfile() == 2 && settings.GetLaptopSensitivity() == 175
          && settings.GetControllerMappingForDecoding() == saved, "diagnostics preserve controls");
#endif
    return EXIT_SUCCESS;
}

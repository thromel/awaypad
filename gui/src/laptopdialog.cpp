// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "laptopdialog.h"
#include "laptopinput.h"
#include "framediagnostics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QSlider>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {
class StickPreview final : public QWidget
{
public:
    explicit StickPreview(QWidget *parent) : QWidget(parent)
    {
        setObjectName("stickPreview");
        setAccessibleName(tr("Controller preview. Press Tab to leave."));
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setMinimumSize(440, 202);
        decay.setSingleShot(true);
        connect(&decay, &QTimer::timeout, this, [this] {
            if (input.centerPointer())
                update();
        });
    }

    LaptopInput input;

protected:
    void focusInEvent(QFocusEvent *) override { update(); }
    void focusOutEvent(QFocusEvent *) override
    {
        decay.stop();
        input.reset();
        update();
    }
    void leaveEvent(QEvent *) override
    {
        decay.stop();
        if (input.centerPointer())
            update();
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (hasFocus() && input.pointerEnabled() && !event->buttons()) {
            if (input.pointer(event->position()))
                update();
            decay.start(LaptopInput::PointerTimeoutMs);
        }
    }
    void mousePressEvent(QMouseEvent *) override
    {
        setFocus(Qt::MouseFocusReason);
        input.centerPointer();
        update();
    }
    void keyPressEvent(QKeyEvent *event) override { key(event, true); }
    void keyReleaseEvent(QKeyEvent *event) override { key(event, false); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(QColor("#111a28"));
        painter.setPen(QPen(QColor(hasFocus() ? "#66baff" : "#34435a"), 2));
        painter.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 12, 12);
        const auto &state = input.state();
        const auto stick = [&](int x, int16_t dx, int16_t dy, const QString &name, const QColor &color) {
            const QPointF center(x, height() / 2 - 5);
            const int radius = qMin(64, height() / 2 - 42);
            painter.setBrush(QColor("#1c293d"));
            painter.setPen(QPen(QColor("#465774"), 1));
            painter.drawEllipse(center, radius, radius);
            painter.drawLine(center - QPointF(radius, 0), center + QPointF(radius, 0));
            painter.drawLine(center - QPointF(0, radius), center + QPointF(0, radius));
            painter.setBrush(color);
            painter.setPen(Qt::NoPen);
            painter.drawEllipse(center + QPointF(dx, dy) * ((radius - 10) / 32767.0), 9, 9);
            painter.setPen(color);
            painter.drawText(QRect(x - width() / 4, 6, width() / 2, 24), Qt::AlignCenter, name);
        };
        stick(width() / 4, state.left_x, state.left_y,
              input.laptopEnabled() ? tr("Move  ·  W A S D") : tr("Left stick"), QColor("#75ceff"));
        stick(3 * width() / 4, state.right_x, state.right_y,
              input.laptopEnabled() ? tr("Camera  ·  I J K L") : tr("Right stick"), QColor("#7de3c0"));

        QStringList actions;
        for (int i = 0; i < CHIAKI_CONTROLLER_BUTTONS_COUNT; ++i)
            if (state.buttons & (1u << i))
                actions << Settings::GetChiakiControllerButtonName(1 << i);
        if (state.l2_state) actions << QStringLiteral("L2");
        if (state.r2_state) actions << QStringLiteral("R2");
        const auto hint = !hasFocus() ? tr("Click here or press Tab to try the controls")
                : actions.isEmpty() ? tr("Try the keys here  ·  Tab to leave") : actions.join("  +  ");
        painter.setPen(QColor("#e0e9fa"));
        painter.drawText(QRect(10, height() - 35, width() - 20, 25), Qt::AlignCenter,
                         fontMetrics().elidedText(hint, Qt::ElideRight, width() - 20));
    }

private:
    QTimer decay;

    void key(QKeyEvent *event, bool pressed)
    {
        // The preview owns Return and Escape (Cross and PS), never the rest
        // of the dialog. Tab is handled by QWidget's focus traversal.
        if (input.key(event->key(), pressed, event->isAutoRepeat()))
            update();
        event->accept();
    }
};

QLabel *paragraph(const QString &text)
{
    auto *label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QWidget *profilePanel(const QMap<Qt::Key, int> &keys, int profile, int sensitivity)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setSpacing(12);
    auto *preset = new QComboBox;
    preset->setObjectName("laptopProfile");
    preset->setAccessibleName(QObject::tr("Keyboard layout"));
    preset->addItems({QObject::tr("Original bindings"), QObject::tr("Keyboard"),
                      QObject::tr("Keyboard + pointer camera")});
    preset->setCurrentIndex(profile);
    layout->addWidget(preset);
    auto *help = paragraph({});
    layout->addWidget(help);
    auto *preview = new StickPreview(page);
    layout->addWidget(preview, 1);
    auto *gainRow = new QHBoxLayout;
    auto *gain = new QSlider(Qt::Horizontal);
    gain->setObjectName("laptopSensitivity");
    gain->setAccessibleName(QObject::tr("Pointer sensitivity"));
    gain->setRange(25, 200);
    gain->setValue(sensitivity);
    auto *percent = new QLabel;
    percent->setMinimumWidth(55);
    gainRow->addWidget(new QLabel(QObject::tr("Pointer sensitivity")));
    gainRow->addWidget(gain, 1);
    gainRow->addWidget(percent);
    layout->addLayout(gainRow);
    auto *warning = paragraph({});
    layout->addWidget(warning);
    const auto configure = [=] {
        const bool laptop = preset->currentIndex() != 0;
        const bool pointer = preset->currentIndex() == 2;
        preview->input.configure(keys, preset->currentIndex(), gain->value());
        preview->update();
        gain->setEnabled(pointer);
        percent->setText(QString::number(gain->value()) + "%");
        QString text = laptop ? QObject::tr("Hold Shift for half speed. Both laptop layouts enable keyboard input while selected.")
                              : QObject::tr("Your original key bindings and Keyboard as controller setting apply in game. The preview always accepts keys.");
        if (pointer)
            text += " " + QObject::tr("Move inside the preview to look around. The stick centers when you stop. Dragging is reserved for Mouse Touchpad.");
        help->setText(text);

        QStringList conflicts;
        if (laptop) {
            for (auto key : {Qt::Key_W, Qt::Key_A, Qt::Key_S, Qt::Key_D, Qt::Key_I,
                             Qt::Key_J, Qt::Key_K, Qt::Key_L, Qt::Key_Shift}) {
                if (keys.contains(key))
                    conflicts << (key == Qt::Key_Shift ? QObject::tr("Shift") : QKeySequence(key).toString())
                                 + " · " + Settings::GetChiakiControllerButtonName(keys.value(key));
            }
        }
        warning->setText(conflicts.isEmpty() ? QObject::tr("Your saved bindings stay intact.")
                          : QObject::tr("Temporarily overridden — %1").arg(conflicts.join(", ")));
    };
    QObject::connect(preset, &QComboBox::currentIndexChanged, page, configure);
    QObject::connect(gain, &QSlider::valueChanged, page, configure);
    configure();
    preview->setFocus();
    return page;
}

#ifdef Q_OS_MACOS
QString summaryText(const FrameDiagnostics::Summary &s)
{
    if (!s.frames)
        return QObject::tr("No samples yet. Start a direct 60 fps PS5 session over PSN with recording enabled.");
    const auto metric = [](double ms, size_t samples) {
        return samples ? QObject::tr("%1 ms").arg(ms, 0, 'f', 1) : QStringLiteral("—");
    };
    QString gap;
    if (s.gaps) {
        gap = QObject::tr("%1 with a receive wait over 50 ms\nLast gap   %2   ·   Receive wait   %3")
                .arg(s.gapsWithReceiveWait).arg(QString::fromStdString(s.lastGap))
                .arg(metric(s.lastGapReceiveWaitUs / 1000.0, s.lastGapReceiveWaitUs != 0));
    }
    const auto fps = s.intervalSamples ? QObject::tr("%1 fps").arg(s.presentedFps, 0, 'f', 1) : QStringLiteral("—");
    return QObject::tr("%1   ·   %2 shown on Metal   ·   %3 fallback\n"
                       "%4 discarded by queue   ·   %5 dropped by Metal   ·   %6 skipped\n"
                       "Gaps over 50 ms   %7     %8\n\n"
                       "95th percentile\n"
                       "Display interval   %9\n"
                       "First video packet to display   %10\n"
                       "Queue entry to display   %11\n"
                       "Submission to GPU completion   %12\n\n"
                       "%13 lost before decode   ·   %14 repaired   ·   %15 superseded in decoder   ·   %16 repeated timestamps")
        .arg(fps).arg(s.presented).arg(s.fallback).arg(s.discarded).arg(s.dropped)
        .arg(s.skipped).arg(s.gaps).arg(gap)
        .arg(metric(s.intervalP95Ms, s.intervalSamples)).arg(metric(s.packetP95Ms, s.packetSamples))
        .arg(metric(s.localP95Ms, s.localSamples)).arg(metric(s.gpuP95Ms, s.gpuSamples))
        .arg(s.lost).arg(s.repaired).arg(s.superseded).arg(s.repeated);
}

QWidget *diagnosticPanel(Settings *settings, QDialog *dialog, const std::shared_ptr<FrameDiagnostics> &trace)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setSpacing(10);
    auto *enabled = new QCheckBox(QObject::tr("Record frame timings in memory"));
    enabled->setChecked(settings->GetFrameDiagnosticsEnabled());
    layout->addWidget(enabled);
    layout->addWidget(paragraph(QObject::tr("Keep up to 4,096 recent frames for direct 60 fps PS5 streams over PSN. "
            "Metal reports presentation times. Show Stream Stats adds live readings. Export includes relative times and outcomes only.")));
    auto *prediction = new QCheckBox(QObject::tr("Predict recurring gaps"));
    prediction->setChecked(settings->GetGapPredictionEnabled());
    layout->addWidget(prediction);
    layout->addWidget(paragraph(QObject::tr("Prediction can briefly hold a frame up to 50 ms. Turn it off to compare immediate release with the same renderer. Both switches apply on the next connection.")));
    auto *summary = paragraph({});
    layout->addWidget(summary, 1);
    auto *exportButton = new QPushButton(QObject::tr("Export timing CSV…"));
    exportButton->setAutoDefault(false);
    layout->addWidget(exportButton, 0, Qt::AlignLeft);
    auto *status = paragraph({});
    layout->addWidget(status);
    const auto refresh = [=] {
        auto stats = trace ? trace->snapshot().summary : FrameDiagnostics::Summary{};
        summary->setText(summaryText(stats));
        exportButton->setEnabled(stats.frames != 0);
    };
    if (trace) {
        auto *timer = new QTimer(page);
        QObject::connect(timer, &QTimer::timeout, page, [=] {
            if (page->isVisible())
                refresh();
        });
        timer->start(1000);
    }
    refresh();
    QObject::connect(dialog, &QDialog::accepted, page, [=] {
        if (settings->GetFrameDiagnosticsEnabled() != enabled->isChecked())
            settings->SetFrameDiagnosticsEnabled(enabled->isChecked());
        if (settings->GetGapPredictionEnabled() != prediction->isChecked())
            settings->SetGapPredictionEnabled(prediction->isChecked());
    });
    QObject::connect(exportButton, &QPushButton::clicked, page, [=] {
        if (!trace)
            return;
        // Freeze the selected window before the user browses for a destination.
        const auto snapshot = trace->snapshot();
        const auto path = QFileDialog::getSaveFileName(page, QObject::tr("Export frame timings"),
            QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + "/AwayPad-frames.csv",
            QObject::tr("CSV files (*.csv)"));
        if (path.isEmpty())
            return;
        const auto csv = snapshot.csv();
        QSaveFile output(path);
        if (!output.open(QIODevice::WriteOnly) ||
                !output.setPermissions(QFile::ReadOwner | QFile::WriteOwner) ||
                output.write(csv.data(), qint64(csv.size())) != qint64(csv.size()) || !output.commit()) {
            status->setText(QObject::tr("Could not save the CSV. Try another location."));
            return;
        }
        status->setText(QObject::tr("Saved %1 frame records.").arg(snapshot.summary.frames));
    });
    return page;
}
#endif
}

LaptopDialog::LaptopDialog(Settings *settings, bool diagnosticsTab, std::shared_ptr<FrameDiagnostics> diagnostics)
{
#ifdef Q_OS_MACOS
    setWindowTitle(settings ? tr("AwayPad settings") : tr("AwayPad · Offline preview"));
#else
    setWindowTitle(settings ? tr("Chiaki settings") : tr("Chiaki · Offline preview"));
#endif
    auto *layout = new QVBoxLayout(this);
    auto *tabs = new QTabWidget;
    layout->addWidget(tabs);
    QMap<Qt::Key, int> keys;
    if (settings) {
        keys = settings->GetControllerMappingForDecoding();
    } else {
        const auto defaults = Settings::DefaultControllerMapping();
        for (auto it = defaults.cbegin(); it != defaults.cend(); ++it)
            keys[it.value()] = it.key();
    }
    auto *controls = profilePanel(keys, settings ? settings->GetLaptopProfile() : 1,
                                 settings ? settings->GetLaptopSensitivity() : 100);
    tabs->addTab(controls, tr("Laptop controls"));
#ifdef Q_OS_MACOS
    if (settings) {
        tabs->addTab(diagnosticPanel(settings, this, diagnostics), tr("Frame diagnostics"));
        if (diagnosticsTab)
            tabs->setCurrentIndex(1);
    }
#else
    Q_UNUSED(diagnosticsTab);
    Q_UNUSED(diagnostics);
#endif
    if (settings) {
        connect(this, &QDialog::accepted, this, [=] {
            const int profile = controls->findChild<QComboBox *>("laptopProfile")->currentIndex();
            const int gain = controls->findChild<QSlider *>("laptopSensitivity")->value();
            if (profile != settings->GetLaptopProfile())
                settings->SetLaptopProfile(profile);
            if (gain != settings->GetLaptopSensitivity())
                settings->SetLaptopSensitivity(gain);
            settings->Sync();
        });
    } else {
        layout->addWidget(paragraph(tr("Preview only. No console connection or changes to your profile.")));
    }
    auto *buttons = new QDialogButtonBox(settings ? QDialogButtonBox::Save | QDialogButtonBox::Cancel
                                                 : QDialogButtonBox::StandardButtons(QDialogButtonBox::Close));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    resize(540, 510);
    if (tabs->currentIndex() == 0)
        controls->findChild<QWidget *>("stickPreview")->setFocus();
}

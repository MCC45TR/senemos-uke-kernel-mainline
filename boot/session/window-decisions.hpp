// SPDX-License-Identifier: MIT
#pragma once

#include "frames.hpp"
#include <QApplication>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSocketNotifier>
#include <QTimer>
#include <functional>

namespace uke::session {
// Messages stay on the pinned system_server channel. No titles, icons,
// button labels or other UI content are accepted from the guest.
struct WindowDecision {
    enum Action : int32_t { ask = 1, withdraw, keep, confirm };
    uint32_t magic = 0x31444b55; // UKD1
    Action action = ask;
    int32_t sequence = 0, request = 0;
    bool valid() const {
        return magic == 0x31444b55 && action >= ask && action <= confirm &&
               sequence > 0 && request > 0;
    }
    bool descriptor() const { return false; }
};
static_assert(sizeof(WindowDecision) == 16);

class WindowDecisions final : public QObject {
    frames::Fd peer;
    QSocketNotifier input{QSocketNotifier::Read};
    QTimer deadline;
    std::function<void()> lost;
    QMessageBox* prompt = nullptr;
    WindowDecision current;

    void dismiss() {
        deadline.stop();
        if (!prompt) return;
        prompt->disconnect(this);
        prompt->hide();
        prompt->deleteLater();
        prompt = nullptr;
    }

    void fail() {
        stop();
        lost();
    }

    void answer(bool yes) {
        if (!prompt) return;
        dismiss();
        auto reply = current;
        reply.action = yes ? WindowDecision::confirm : WindowDecision::keep;
        if (!frames::sendPacket(peer.value, reply)) fail();
    }

    void read() {
        WindowDecision next;
        frames::Fd extra;
        if (!frames::receive(peer.value, next, extra)) return fail();
        if (next.action == WindowDecision::withdraw) {
            if (next.sequence != current.sequence || next.request != current.request) return fail();
            dismiss();
            return;
        }
        if (next.action != WindowDecision::ask || prompt ||
                int64_t(next.sequence) != int64_t(current.sequence) + 1) return fail();
        current = next;
        bool tr = QLocale().language() == QLocale::Turkish;
        prompt = new QMessageBox;
        prompt->setOption(QMessageBox::Option::DontUseNativeDialog);
        prompt->setTextFormat(Qt::PlainText);
        prompt->setWindowTitle(tr ? QStringLiteral("Android penceresi") : QStringLiteral("Android window"));
        prompt->setText(tr ? QStringLiteral("Bu Android penceresi kapatılsın mı?")
                           : QStringLiteral("Close this Android window?"));
        prompt->setInformativeText((tr ? QStringLiteral("Pencere %1 · Kaydedilmemiş değişiklikler kaybolabilir.")
                                       : QStringLiteral("Window %1 · Unsaved changes may be lost.")).arg(next.request));
        auto* keep = prompt->addButton(tr ? QStringLiteral("Açık tut") : QStringLiteral("Keep open"),
                                       QMessageBox::RejectRole);
        auto* close = prompt->addButton(tr ? QStringLiteral("Kapat") : QStringLiteral("Close"),
                                        QMessageBox::DestructiveRole);
        prompt->setDefaultButton(keep);
        prompt->setEscapeButton(keep);
        prompt->setWindowModality(Qt::ApplicationModal);
        connect(prompt, &QDialog::finished, this, [this, close](int) {
            answer(prompt && prompt->clickedButton() == close);
        });
        deadline.start(25000);
        prompt->show();
    }

public:
    explicit WindowDecisions(std::function<void()> onLoss) : lost(std::move(onLoss)) {
        deadline.setSingleShot(true);
        deadline.setTimerType(Qt::PreciseTimer);
        connect(&deadline, &QTimer::timeout, this, [this] { answer(false); });
        connect(&input, &QSocketNotifier::activated, this, [this] { read(); });
    }
    ~WindowDecisions() override { stop(); }

    bool attach(int fd) {
        if (peer.value >= 0 || !lost || !qobject_cast<QApplication*>(QCoreApplication::instance()) ||
                !frames::endpoint(fd)) return false;
        peer.reset(fcntl(fd, F_DUPFD_CLOEXEC, 3));
        if (peer.value < 0) return false;
        input.setSocket(peer.value);
        input.setEnabled(true);
        return true;
    }

    void stop() {
        input.setEnabled(false);
        dismiss();
        peer.reset();
    }
};
} // namespace uke::session

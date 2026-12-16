// SPDX-License-Identifier: MIT
#pragma once
#include "frames.hpp"
#include "contacts.hpp"
#include "views.hpp"
#include <QSocketNotifier>
#include <algorithm>
#include <cmath>

namespace uke::session {
// One instance per authorized view. All operations run on the GUI thread.
// Destroy the channel on retire. Queue supervisor work from either callback.
class FrameChannel final : public QObject {
    using Notify = std::function<void(ViewId)>;
    frames::Fd socket;
    Views& views;
    Notify lost;
    View view{};
    frames::Packet route{};
    uint64_t last = 0;
    uint64_t accepted = 0;
    uint64_t contactSerial = 0;
    bool drawn = false;
    std::set<int> touching;
    QSocketNotifier notifier;

    void fail() {
        if (socket.value < 0) return;
        notifier.setEnabled(false);
        socket.reset();
        views.submit(view, {}, Content::protectedFrame);
        lost(view.id);
    }

    void readFrame() {
        using namespace frames;
        Packet p;
        Fd pixels;
        if (!receive(socket.value, p, pixels) || p.kind != Kind::pixels ||
            p.view != route.view || p.revision > route.revision ||
            p.serial <= last || !immutable(pixels.value, p.bytes())) {
            fail();
            return;
        }
        last = p.serial;
        // An old frame can cross a newer configure in flight. Acknowledge
        // it without mapping or presenting it so the producer can move on.
        if (p.revision == route.revision) {
            if (!p.sameRoute(route)) return fail();
            void* ptr = mmap(nullptr, p.bytes(), PROT_READ, MAP_SHARED, pixels.value, 0);
            if (ptr == MAP_FAILED) return fail();
            {
                const QImage image(static_cast<const uchar*>(ptr), int(p.width), int(p.height),
                                   int(p.width * 4), QImage::Format_RGB32);
                // Views copies synchronously. A temporarily hidden window may
                // discard the image without affecting another view's stream.
                if (views.submit(view, image, Content::publicFrame)) {
                    accepted = p.serial;
                    drawn = true;
                }
            }
            munmap(ptr, p.bytes());
        }
        p.kind = Kind::consumed;
        if (!sendPacket(socket.value, p)) fail();
    }

public:
    // The view owns a copy. This does not establish physical scanout.
    uint64_t lastAccepted() const { return accepted; }

    FrameChannel(frames::Fd owned, Views& target, const View& initial, Notify disconnected,
                 bool waitForOwner = false)
        : socket(std::move(owned)), views(target), lost(std::move(disconnected)),
          notifier(socket.value, QSocketNotifier::Read, this) {
        if (!frames::endpoint(socket.value) || !lost || !configure(initial))
            throw std::invalid_argument("invalid initial Android display channel");
        notifier.setEnabled(!waitForOwner);
        connect(&notifier, &QSocketNotifier::activated, this, [this] { readFrame(); });
    }

    void activate() {
        if (socket.value < 0 || notifier.isEnabled()) return;
        // No image may precede the supervisor's explicit start. Reject
        // prequeued data and a peer that closed during task placement.
        char byte;
        ssize_t n;
        do { n = recv(socket.value, &byte, 1, MSG_DONTWAIT | MSG_PEEK); }
        while (n < 0 && errno == EINTR);
        if (n >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) return fail();
        notifier.setEnabled(true);
    }
    bool active() const { return notifier.isEnabled(); }

    // Only forward gestures which began on the current, visible revision.
    // A full channel loses its lease instead of silently dropping an UP.
    void contactsFor(const View& target, const Pointer& input) {
        using Tool = QPointingDevice::PointerType;
        if (target != view || !drawn || !active()) return;
        contacts::Packet packet;
        auto& s = packet.sample;
        const bool cancel = input.kind == QEvent::TouchCancel;
        const bool finger = input.kind == QEvent::TouchBegin || input.kind == QEvent::TouchUpdate ||
                            input.kind == QEvent::TouchEnd || (cancel && input.tool == Tool::Finger);
        const bool tablet = input.kind == QEvent::TabletPress || input.kind == QEvent::TabletMove ||
                            input.kind == QEvent::TabletRelease;
        if (finger) s.tool = contacts::finger;
        else if ((tablet || cancel) && (input.tool == Tool::Pen || input.tool == Tool::Eraser))
            s.tool = input.tool == Tool::Pen ? contacts::pen : contacts::eraser;
        else return;
        const bool begin = input.kind == QEvent::TouchBegin || input.kind == QEvent::TabletPress;
        if (!begin && !touching.contains(s.tool)) return;
        if (begin && !touching.insert(s.tool).second) return fail();
        if (!cancel) {
            if (input.points.empty() || input.points.size() > 16 ||
                !std::isfinite(input.tilt.x()) || !std::isfinite(input.tilt.y())) return fail();
            s.tiltX = qRound(std::clamp(input.tilt.x(), -90., 90.) * 100.);
            s.tiltY = qRound(std::clamp(input.tilt.y(), -90., 90.) * 100.);
            for (const auto& p : input.points) {
                if (!std::isfinite(p.pixels.x()) || !std::isfinite(p.pixels.y()) ||
                    !std::isfinite(p.pressure)) return fail();
                auto& q = s.points[s.count++];
                q.id = finger ? p.id : 0;
                if (tablet) q.phase = begin ? contacts::down :
                        input.kind == QEvent::TabletRelease ? contacts::up : contacts::move;
                else switch (p.state) {
                    case QEventPoint::State::Pressed: q.phase = contacts::down; break;
                    case QEventPoint::State::Updated: q.phase = contacts::move; break;
                    case QEventPoint::State::Released: q.phase = contacts::up; break;
                    case QEventPoint::State::Stationary: q.phase = contacts::stationary; break;
                    default: return fail();
                }
                q.x = qRound(std::clamp(p.pixels.x() * 256., 0., route.width * 256. - 1.));
                q.y = qRound(std::clamp(p.pixels.y() * 256., 0., route.height * 256. - 1.));
                q.pressure = qRound(std::clamp(p.pressure, 0., 1.) * 1000.);
            }
        }
        if (cancel || input.kind == QEvent::TouchEnd || input.kind == QEvent::TabletRelease)
            touching.erase(s.tool);
        packet.view = route.view;
        packet.revision = route.revision;
        packet.serial = ++contactSerial;
        if (!frames::sendPacket(socket.value, packet)) fail();
    }

    bool configure(const View& next) {
        if (socket.value < 0 || (view.id && (next.id != view.id || view.task != next.task ||
            next.revision <= view.revision))) return false;
        frames::Packet p;
        p.view = next.id;
        p.revision = next.revision;
        p.width = next.pixels.width();
        p.height = next.pixels.height();
        p.dpi = qRound(next.scale * 160);
        p.milliHz = next.milliHz;
        if (!frames::sendPacket(socket.value, p)) {
            if (view.id) fail();
            return false;
        }
        view = next;
        route = p;
        drawn = false;
        touching.clear();
        return true;
    }
    ~FrameChannel() override {
        notifier.setEnabled(false);
        if (socket.value >= 0) views.submit(view, {}, Content::protectedFrame);
    }
};
} // namespace uke::session

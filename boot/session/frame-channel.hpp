// SPDX-License-Identifier: MIT
#pragma once
#include "frames.hpp"
#include "views.hpp"
#include <QSocketNotifier>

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
                if (views.submit(view, image, Content::publicFrame)) accepted = p.serial;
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
        return true;
    }
    ~FrameChannel() override {
        notifier.setEnabled(false);
        if (socket.value >= 0) views.submit(view, {}, Content::protectedFrame);
    }
};
} // namespace uke::session

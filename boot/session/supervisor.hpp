// SPDX-License-Identifier: MIT
#pragma once
#include "control.hpp"
#include "presentation.hpp"
#include <QTimer>

namespace uke::session {
// GUI thread only. The session owner supplies an already authorized, private
// endpoint and calls revoke() on seat loss, lock, profile change or logout.
class Supervisor final : public QObject {
    using Action = control::Action;
    using Input = std::function<void(const View&, TaskId, const Pointer&)>;
    struct Route {
        TaskId request;
        TaskId task = 0;
        bool bound = false;
    };
public:
    enum class Mode { windows, outputs };
private:
    frames::Fd controlFd;
    const Mode mode;
    std::function<void()> ended;
    Input input;
    std::map<ViewId, Route> routes;
    std::set<TaskId> pending;
    TaskId sequence = 0;
    ViewId highest = 0;
    bool started = false, stopping = false, stopped = false;
    bool contacts = false, mapped = false;
    QSocketNotifier notifier;
    Presentation ui;

    void scheduleStop() {
        if (stopping) return;
        stopping = true;
        notifier.setEnabled(false);
        controlFd.reset();
        QTimer::singleShot(0, this, [this] { revoke(); });
    }

    bool send(Action kind, ViewId id, TaskId request, int fd = -1) {
        if (!stopping && frames::sendPacket(controlFd.value,
                control::message(kind, id, request), fd)) return true;
        scheduleStop();
        return false;
    }

    bool offer(const View& view, int fd) {
        const auto request = view.task.value_or(0);
        if (stopping || !started || routes.size() >= 16 || view.id <= highest ||
            (mode == Mode::windows ? !pending.erase(request) : request != 0)) {
            scheduleStop();
            return false;
        }
        highest = view.id;
        routes.emplace(view.id, Route{request});
        auto kind = Action::offer;
        if (mapped) kind = view.primary ? Action::primaryOffer : Action::secondaryOffer;
        if (!send(kind, view.id, request, fd)) return false;
        QTimer::singleShot(15000, this, [this, id = view.id] {
            auto it = routes.find(id);
            if (it != routes.end() && !it->second.bound) withdraw(id);
        });
        return true;
    }

    void notice(Change event, const View& view) {
        auto it = routes.find(view.id);
        if (it == routes.end() || stopping) return;
        if (event == Change::closeRequested) send(Action::closeRequest, view.id, it->second.request);
        if (event == Change::retire) {
            send(Action::retired, view.id, it->second.request);
            routes.erase(it);
        }
    }

    void withdraw(ViewId id) {
        auto it = routes.find(id);
        if (stopping || it == routes.end()) return;
        if (it->second.request) ui.removeTask(it->second.request);
        else scheduleStop(); // Loss of the display owner ends the login session.
    }

    void readCommand() {
        control::Command cmd;
        frames::Fd unexpected;
        if (stopping || !frames::receive(controlFd.value, cmd, unexpected)) return scheduleStop();
        if (!started) {
            mapped = mode == Mode::outputs && cmd.action == Action::mappedOutputs;
            if (!mapped && cmd.action != (mode == Mode::windows ? Action::windows : Action::outputs))
                return scheduleStop();
            started = true;
            if (mode == Mode::outputs) ui.showDisplays();
            return;
        }
        if (cmd.action == Action::open) {
            if (mode != Mode::windows || cmd.request != sequence + 1 ||
                pending.size() + routes.size() >= 16) return scheduleStop();
            pending.insert(++sequence);
            ui.showTask(sequence, QStringLiteral("Android"), {720, 540});
            QTimer::singleShot(15000, this, [this, request = sequence] {
                if (pending.contains(request)) scheduleStop();
            });
            return;
        }
        if (cmd.action != Action::bound && cmd.action != Action::finished) return scheduleStop();
        auto it = routes.find(cmd.view);
        // Hot-unplug or a producer exit can cross a previously queued reply.
        if (it == routes.end()) {
            if (cmd.view > highest) scheduleStop();
            return;
        }
        auto& route = it->second;
        if (route.request != cmd.request) return scheduleStop();
        if (cmd.action == Action::finished) return withdraw(cmd.view);
        if (route.bound) return scheduleStop();
        if (cmd.task) {
            for (const auto& [id, other] : routes)
                if (other.task == cmd.task) return scheduleStop();
        }
        if (!ui.activate(cmd.view)) return withdraw(cmd.view);
        route.task = cmd.task;
        route.bound = true;
        send(Action::start, cmd.view, route.request);
    }

public:
    Supervisor(frames::Fd endpoint, Mode expected, std::function<void()> onEnd, Input pointer = {})
        : controlFd(std::move(endpoint)), mode(expected), ended(std::move(onEnd)),
          input(std::move(pointer)), notifier(controlFd.value, QSocketNotifier::Read, this),
          ui([this](const View& v, int fd) { return offer(v, fd); },
             [this](Change event, const View& v) { notice(event, v); },
             [this](ViewId id) { QTimer::singleShot(0, this, [this, id] { withdraw(id); }); },
             [this](const View& v, const Pointer& p) {
                 auto it = routes.find(v.id);
                 if (stopping || it == routes.end() || !it->second.bound) return;
                 if (contacts) ui.sendContacts(v, p);
                 if (input) input(v, it->second.task, p);
             }, true) {
        if (!ended || !frames::endpoint(controlFd.value))
            throw std::invalid_argument("missing session owner");
        connect(&notifier, &QSocketNotifier::activated, this, [this] { readCommand(); });
        QTimer::singleShot(15000, this, [this] { if (!started) scheduleStop(); });
    }

    ~Supervisor() override {
        stopping = true;
        notifier.setEnabled(false);
        ui.clear();
    }
    void enableContacts() {
        if (started || stopping) throw std::logic_error("contact mode must precede the session");
        contacts = true;
    }
    void revoke() {
        if (stopped) return;
        stopped = stopping = true;
        notifier.setEnabled(false);
        controlFd.reset();
        ui.clear();
        routes.clear();
        pending.clear();
        ended();
    }
    size_t count() const { return routes.size(); }
    bool bound(ViewId id) const {
        auto it = routes.find(id);
        return it != routes.end() && it->second.bound;
    }
    uint64_t lastAccepted(ViewId id) const { return ui.lastAccepted(id); }
};
} // namespace uke::session

// SPDX-License-Identifier: MIT
#pragma once

#include <QGuiApplication>
#include <QPainter>
#include <QPointer>
#include <QRasterWindow>
#include <QScreen>
#include <QCloseEvent>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>

namespace uke::session {
using ViewId = std::uint64_t;
using TaskId = std::uint32_t;

struct View {
    ViewId id;
    std::uint64_t revision;
    std::optional<TaskId> task;
    QString output; // Current compositor name, never a persistent display ID.
    QSize pixels;
    qreal scale;
    int milliHz;
    bool operator==(const View&) const = default;
};

enum class Change { configure, closeRequested, retire };
enum class Content { publicFrame, protectedFrame };

// Trusted UI thread only. The producer must already exclude private surfaces.
// Retire a route before migrating a task or detaching its display.
class Views final : public QObject {
    using Notify = std::function<void(Change, const View&)>;
    class Surface final : public QRasterWindow {
        Views& owner;
        QPointer<QScreen> expected;
        QImage frame;
        bool routed() const {
            return screen() && (view.task || screen() == expected);
        }
    public:
        View view;
        Surface(Views& parent, ViewId id, std::optional<TaskId> task, QScreen* output = nullptr)
            : owner(parent), expected(output), view{id, 0, task, {}, {}, 0, 0} {}

        void refresh() {
            if (!routed() || size().isEmpty()) {
                frame = {};
                return;
            }
            const auto scale = devicePixelRatio();
            const View next{view.id, view.revision, view.task, screen()->name(), size() * scale,
                            scale, qRound(screen()->refreshRate() * 1000)};
            if (next == view) return;
            frame = {};
            view = next;
            ++view.revision;
            update();
            owner.notify(Change::configure, view);
        }

        bool submit(const View& target, const QImage& image, Content content) {
            if (target != view || !routed() || !isExposed()) return false;
            if (content != Content::publicFrame) {
                frame = {};
                update();
                return false;
            }
            if (image.isNull() || image.size() != view.pixels ||
                image.format() != QImage::Format_RGB32) return false;
            frame = image.copy();
            update();
            return !frame.isNull();
        }

        void paintEvent(QPaintEvent*) override {
            QPainter painter(this);
            const QRect bounds(QPoint(), size());
            painter.fillRect(bounds, Qt::black);
            if (routed() && !frame.isNull() && frame.size() == size() * devicePixelRatio())
                painter.drawImage(bounds, frame);
        }

        void closeEvent(QCloseEvent* e) override {
            e->ignore();
            owner.notify(Change::closeRequested, view);
        }

        bool event(QEvent* e) override {
            const bool result = QRasterWindow::event(e);
            if (e->type() == QEvent::DevicePixelRatioChange || e->type() == QEvent::Resize ||
                e->type() == QEvent::Expose || e->type() == QEvent::ScreenChangeInternal)
                refresh();
            return result;
        }
    };

    Notify notify;
    ViewId next = 0;
    bool full = false;
    std::map<ViewId, std::unique_ptr<Surface>> live;
    std::map<QScreen*, ViewId> outputs;
    std::map<TaskId, ViewId> tasks;

    void retire(ViewId id) {
        auto node = live.extract(id);
        if (node.empty()) return;
        const auto old = node.mapped()->view;
        node.mapped()->hide();
        node.mapped().reset();
        notify(Change::retire, old);
    }

    void attach(QScreen* screen) {
        if (!full || outputs.contains(screen)) return;
        const auto id = ++next;
        outputs.emplace(screen, id);
        auto& surface = live[id];
        surface = std::make_unique<Surface>(*this, id, std::nullopt, screen);
        surface->setFlags(Qt::Window | Qt::FramelessWindowHint);
        surface->setScreen(screen);
        surface->setTitle(QStringLiteral("Android"));
        surface->setGeometry(screen->geometry());
        surface->showFullScreen();
    }

    void watch(QScreen* screen) {
        connect(screen, &QScreen::refreshRateChanged, this, [this, screen] {
            for (auto& [id, surface] : live)
                if (surface->screen() == screen) surface->refresh();
        });
        attach(screen);
    }

public:
    // Notifications describe surface lifetime. Queue any changes to Views
    // requested by a notification until after the callback returns.
    explicit Views(Notify callback) : notify(std::move(callback)) {
        if (!notify || QGuiApplication::platformName() != QStringLiteral("wayland"))
            throw std::runtime_error("expected Wayland and a view listener");
        for (auto* screen : QGuiApplication::screens()) watch(screen);
        connect(qGuiApp, &QGuiApplication::screenAdded, this, &Views::watch);
        connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen* screen) {
            auto node = outputs.extract(screen);
            if (!node.empty()) retire(node.mapped());
        });
    }

    ~Views() override { clear(); }

    void clear() {
        full = false;
        outputs.clear();
        tasks.clear();
        while (!live.empty()) retire(live.begin()->first);
    }

    void showDisplays() {
        if (full) return;
        clear();
        full = true;
        for (auto* screen : QGuiApplication::screens()) attach(screen);
    }

    ViewId showTask(TaskId task, const QString& title, QSize logicalSize) {
        if (logicalSize.isEmpty() || logicalSize.width() > 8192 || logicalSize.height() > 8192)
            throw std::invalid_argument("invalid task window size");
        if (full) clear();
        if (auto entry = tasks.find(task); entry != tasks.end()) {
            live.at(entry->second)->requestActivate();
            return entry->second;
        }
        const auto id = ++next;
        tasks.emplace(task, id);
        auto& surface = live[id];
        surface = std::make_unique<Surface>(*this, id, task);
        surface->setTitle(title.left(256));
        surface->resize(logicalSize);
        surface->show();
        return id;
    }

    void removeTask(TaskId task) {
        auto node = tasks.extract(task);
        if (!node.empty()) retire(node.mapped());
    }

    bool submit(const View& target, const QImage& image, Content content) {
        const auto route = live.find(target.id);
        return route != live.end() && route->second->submit(target, image, content);
    }
};
} // namespace uke::session

// SPDX-License-Identifier: MIT
#pragma once
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QVariantMap>
#include <unistd.h>
#include <utility>

namespace uke::session {

// One instance per GUI process. A revoked session cannot be rearmed.
class Seat final : public QObject {
    Q_OBJECT
    static constexpr auto service = "org.freedesktop.login1";
    static constexpr auto manager = "org.freedesktop.login1.Manager";
    static constexpr auto root = "/org/freedesktop/login1";
    static constexpr auto session = "org.freedesktop.login1.Session";
    static constexpr auto properties = "org.freedesktop.DBus.Properties";
    QDBusConnection bus;
    QDBusServiceWatcher watcher;
    QString owner, path;
    bool used = false, live = false;

    bool matches(const QVariantMap& values) const {
        auto equal = [&](const QString& key, const QVariant& value) {
            const QVariant found = values.value(key);
            return found.metaType() == value.metaType() && found == value;
        };
        if (!equal("Active", true) || !equal("Remote", false) || !equal("LockedHint", false) ||
            !equal("Class", QStringLiteral("user")) || !equal("State", QStringLiteral("active")) ||
            !equal("Type", QStringLiteral("wayland"))) return false;
        if (values.value("User").metaType() != QMetaType::fromType<QDBusArgument>() ||
            values.value("Seat").metaType() != QMetaType::fromType<QDBusArgument>()) return false;
        const auto user = values.value("User").value<QDBusArgument>();
        const auto seat = values.value("Seat").value<QDBusArgument>();
        if (user.currentSignature() != "(uo)" || seat.currentSignature() != "(so)") return false;
        uint uid = 0;
        QString name;
        QDBusObjectPath userPath, seatPath;
        user.beginStructure();
        user >> uid >> userPath;
        user.endStructure();
        seat.beginStructure();
        seat >> name >> seatPath;
        seat.endStructure();
        return uid == getuid() && !name.isEmpty() && seatPath.path() != "/" && userPath.path() != "/";
    }

private slots:
    void revoke() {
        if (!live) return;
        live = false;
        emit revoked();
    }
    void prepare(bool entering) {
        if (entering) revoke();
    }
    void removed(const QString&, const QDBusObjectPath& object) {
        if (object.path() == path) revoke();
    }
    void changed(const QString& iface, const QVariantMap& changed, const QStringList& invalidated) {
        if (iface != session) return;
        for (auto key : {"Active", "State", "User", "Seat", "Remote", "Class", "Type", "LockedHint"}) {
            if (invalidated.contains(key)) return revoke();
            if (!changed.contains(key)) continue;
            const auto value = changed.value(key);
            if (key == QStringLiteral("Active") && value.metaType().id() == QMetaType::Bool &&
                    value.toBool()) continue;
            if (key == QStringLiteral("LockedHint") && value.metaType().id() == QMetaType::Bool &&
                    !value.toBool()) continue;
            if (key == QStringLiteral("State") && value.metaType().id() == QMetaType::QString &&
                    value.toString() == "active") continue;
            return revoke();
        }
    }

signals:
    void revoked();

public:
    explicit Seat(QDBusConnection connection) : bus(std::move(connection)),
            watcher(service, bus, QDBusServiceWatcher::WatchForOwnerChange) {
        connect(&watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, &Seat::revoke);
    }

    bool acquire() {
        if (used || !bus.isConnected() || !bus.interface()) return false;
        used = true;
        auto name = bus.interface()->serviceOwner(service);
        if (!name.isValid() || name.value().isEmpty()) return false;
        owner = name.value();
        auto resolve = QDBusMessage::createMethodCall(owner, root, manager, "GetSessionByPID");
        resolve << static_cast<uint>(getpid());
        QDBusReply<QDBusObjectPath> result = bus.call(resolve, QDBus::Block, 3000);
        if (!result.isValid()) return false;
        path = result.value().path();
        if (!path.startsWith(QStringLiteral("/org/freedesktop/login1/session/"))) return false;
        // Subscribe before reading the snapshot. Never follow a replacement
        // service or select a seat using environment variables.
        if (!bus.connect(owner, path, session, "Lock", this, SLOT(revoke())) ||
            !bus.connect(owner, root, manager, "PrepareForSleep", this, SLOT(prepare(bool))) ||
            !bus.connect(owner, root, manager, "PrepareForShutdown", this, SLOT(prepare(bool))) ||
            !bus.connect(owner, root, manager, "SessionRemoved", this,
                         SLOT(removed(QString,QDBusObjectPath))) ||
            !bus.connect(owner, path, properties, "PropertiesChanged", this,
                         SLOT(changed(QString,QVariantMap,QStringList))) ||
            !bus.connect({}, "/org/freedesktop/DBus/Local", "org.freedesktop.DBus.Local",
                         "Disconnected", this, SLOT(revoke()))) return false;
        live = true;
        live = current();
        return live;
    }

    // Check the originally subscribed login again after a user prompt.
    // Never reacquire a revoked seat or follow a replacement owner.
    bool current() const {
        if (!live || !bus.isConnected() || !bus.interface()) return false;
        auto flags = QDBusMessage::createMethodCall(owner, root, properties, "GetAll");
        flags << QString::fromLatin1(manager);
        QDBusReply<QVariantMap> state = bus.call(flags, QDBus::Block, 3000);
        if (!state.isValid()) return false;
        for (auto key : {"PreparingForSleep", "PreparingForShutdown"}) {
            auto flag = state.value().value(key);
            if (flag.metaType().id() != QMetaType::Bool || flag.toBool()) return false;
        }
        auto request = QDBusMessage::createMethodCall(owner, path, properties, "GetAll");
        request << QString::fromLatin1(session);
        QDBusReply<QVariantMap> snapshot = bus.call(request, QDBus::Block, 3000);
        if (!snapshot.isValid() || !matches(snapshot.value())) return false;
        auto current = bus.interface()->serviceOwner(service);
        return live && current.isValid() && current.value() == owner;
    }
};
} // namespace uke::session

/**
 *  OSM
 *  Copyright (C) 2026

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#ifndef WEBREMOTE_H
#define WEBREMOTE_H

#include <QObject>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QQuickItem>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QVariant>
#include <QDateTime>

#include "shared/source_shared.h"

class SourceList;
class Generator;
class SplLogger;

/**
 * Web remote: a small web server built into OSM, so an iPad (or any phone or
 * computer with a browser) on the same network can watch the charts and SPL and
 * run the things you need while walking the room: generator on/off, capture,
 * spatial average, find delay, track, SPL log.
 *
 * All the measuring and maths stay on this computer; the browser only draws the
 * results, so old iPads cope. It follows this computer's settings: the current
 * view's charts with their smoothing, ranges and meters.
 *
 * Plain HTTP: the page and its script come from the app (qrc:/web), live data is
 * sent ten times a second as server-sent events (/events), and taps come back as
 * POST /cmd. A 4-digit PIN keeps other people on the venue Wi-Fi out.
 */
class WebRemote : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool listening READ listening NOTIFY statusChanged)
    Q_PROPERTY(int port READ port WRITE setPort NOTIFY portChanged)
    Q_PROPERTY(QString pin READ pin NOTIFY pinChanged)
    Q_PROPERTY(QStringList addresses READ addresses NOTIFY statusChanged)
    Q_PROPERTY(int clients READ clients NOTIFY statusChanged)
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)

    // pushed from QML so the remote can show them
    Q_PROPERTY(QVariantList views READ views WRITE setViews NOTIFY viewsChanged)
    Q_PROPERTY(QString currentView READ currentView WRITE setCurrentView NOTIFY viewsChanged)
    Q_PROPERTY(bool spatialActive READ spatialActive WRITE setSpatialActive NOTIFY spatialChanged)
    Q_PROPERTY(int spatialCount READ spatialCount WRITE setSpatialCount NOTIFY spatialChanged)

    static constexpr int FRAME_MS = 100;
    static constexpr qint64 MAX_BACKLOG = 256 * 1024; //!< skip frames for a client that can't keep up

public:
    WebRemote(SourceList *sourceList, Generator *generator, SplLogger *splLogger, QObject *parent = nullptr);
    ~WebRemote() override;

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    bool listening() const { return m_server.isListening(); }
    int port() const { return m_port; }
    void setPort(int port);
    QString pin() const { return m_pin; }
    QStringList addresses() const;
    int clients() const { return m_streams.size(); }
    QString error() const { return m_error; }

    QVariantList views() const { return m_views; }
    void setViews(const QVariantList &views);
    QString currentView() const { return m_currentView; }
    void setCurrentView(const QString &id);
    bool spatialActive() const { return m_spatialActive; }
    void setSpatialActive(bool active);
    int spatialCount() const { return m_spatialCount; }
    void setSpatialCount(int count);

    //! a chart of the main window (slot 1-3): its root item, the VariableChart and,
    //! for Numeric charts, the meter table model
    Q_INVOKABLE void setChart(int slot, QQuickItem *root, QObject *chart, QObject *meters);
    Q_INVOKABLE void clearChart(int slot, QQuickItem *root);
    Q_INVOKABLE void newPin();

signals:
    void enabledChanged();
    void statusChanged();
    void portChanged();
    void pinChanged();
    void viewsChanged();
    void spatialChanged();
    //! commands QML carries out (capture, spatial average, views)
    void command(const QString &name, const QVariantMap &args);

private slots:
    void onNewConnection();
    void sendFrame();

private:
    struct ChartSlot {
        QPointer<QQuickItem> root;
        QPointer<QObject> chart;
        QPointer<QObject> meters;
    };
    struct Client {
        QByteArray buffer;
    };

    void restart();
    void stop();
    void handleRequest(QTcpSocket *socket, const QByteArray &method, const QByteArray &path,
                       const QHash<QByteArray, QByteArray> &query, const QByteArray &body);
    void sendResponse(QTcpSocket *socket, int status, const QByteArray &type, const QByteArray &body);
    void serveFile(QTcpSocket *socket, const QString &path);
    bool checkPin(QTcpSocket *socket, const QString &pin);
    QJsonObject runCommand(const QString &name, const QJsonObject &args);

    QJsonObject state() const;
    QJsonArray sourcesState() const;
    QJsonObject generatorState() const;
    QJsonObject logState() const;
    QJsonObject chartState(int slot, const ChartSlot &chart) const;
    void collectDrawn(SourceList *list, QObject *plot, std::vector<Shared::Source> &out) const;

    SourceList *m_sourceList;
    Generator *m_generator;
    SplLogger *m_splLogger;

    QTcpServer m_server;
    QTimer m_timer;
    QHash<QTcpSocket *, Client> m_requests;
    QList<QPointer<QTcpSocket>> m_streams;
    QHash<QString, QList<qint64>> m_failures; //!< wrong PINs per address, to slow guessing

    bool m_enabled = false;
    int m_port = 8080;
    QString m_pin;
    QString m_error;

    ChartSlot m_charts[4];
    QVariantList m_views;
    QString m_currentView;
    bool m_spatialActive = false;
    int m_spatialCount = 0;
};

#endif // WEBREMOTE_H

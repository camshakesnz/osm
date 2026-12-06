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
#include "webremote.h"

#include <QFile>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QSettings>
#include <QUrlQuery>
#include <cmath>

#include "sourcelist.h"
#include "spllogger.h"
#include "abstract/source.h"
#include "source/group.h"
#include "generator/generator.h"
#include "chart/plot.h"
#include "chart/frequencybasedserieshelper.h"
#include "chart/meterplot.h"
#include "model/metertablemodel.h"

namespace {

//! the charts' band maths, for one source
class Bands : public Chart::FrequencyBasedSeriesHelper
{
public:
    explicit Bands(Shared::Source source) : m_source(std::move(source)) {}
    const Shared::Source &source() const override
    {
        return m_source;
    }
    using FrequencyBasedSeriesHelper::iterate;

private:
    Shared::Source m_source;
};

double r1(double v)
{
    return std::round(v * 10.0) / 10.0;
}
double r2(double v)
{
    return std::round(v * 100.0) / 100.0;
}
double rf(double f)
{
    return f >= 100 ? std::round(f) : r1(f);
}
QJsonValue num(double v, double (*round)(double) = r1)
{
    return std::isfinite(v) ? QJsonValue(round(v)) : QJsonValue();
}
QString kindOf(const Shared::Source &source)
{
    return source ? source->objectName() : QString();
}

const QHash<QString, QByteArray> &contentTypes()
{
    static const QHash<QString, QByteArray> types {
        {"html", "text/html; charset=utf-8"},
        {"js", "application/javascript; charset=utf-8"},
        {"css", "text/css; charset=utf-8"},
        {"png", "image/png"},
        {"svg", "image/svg+xml"},
        {"json", "application/json"},
    };
    return types;
}

} // namespace

WebRemote::WebRemote(SourceList *sourceList, Generator *generator, SplLogger *splLogger, QObject *parent) :
    QObject(parent), m_sourceList(sourceList), m_generator(generator), m_splLogger(splLogger)
{
    QSettings settings;
    settings.beginGroup("webRemote");
    m_port = settings.value("port", 8080).toInt();
    m_pin = settings.value("pin").toString();
    const bool enabled = settings.value("enabled", false).toBool();
    settings.endGroup();
    if (m_pin.length() != 4) {
        newPin();
    }

    m_timer.setInterval(FRAME_MS);
    connect(&m_timer, &QTimer::timeout, this, &WebRemote::sendFrame);
    connect(&m_server, &QTcpServer::newConnection, this, &WebRemote::onNewConnection);
    setEnabled(enabled);
}

WebRemote::~WebRemote()
{
    stop();
}

void WebRemote::setEnabled(bool enabled)
{
    if (m_enabled == enabled && (enabled == m_server.isListening())) {
        return;
    }
    m_enabled = enabled;
    QSettings().setValue("webRemote/enabled", m_enabled);
    if (m_enabled) {
        restart();
    } else {
        stop();
    }
    emit enabledChanged();
}

void WebRemote::setPort(int port)
{
    port = std::max(1024, std::min(65535, port));
    if (m_port == port) {
        return;
    }
    m_port = port;
    QSettings().setValue("webRemote/port", m_port);
    emit portChanged();
    if (m_enabled) {
        restart();
    }
}

void WebRemote::newPin()
{
    m_pin = QString("%1").arg(QRandomGenerator::global()->bounded(10000), 4, 10, QChar('0'));
    QSettings().setValue("webRemote/pin", m_pin);
    // anyone connected with the old PIN has to enter the new one
    for (auto &stream : m_streams) {
        if (stream) {
            stream->disconnectFromHost();
        }
    }
    emit pinChanged();
}

void WebRemote::restart()
{
    stop();
    if (!m_server.listen(QHostAddress::AnyIPv4, static_cast<quint16>(m_port))) {
        m_error = tr("port %1 is in use: pick another").arg(m_port);
    } else {
        m_error.clear();
    }
    emit statusChanged();
}

void WebRemote::stop()
{
    m_timer.stop();
    for (auto &stream : m_streams) {
        if (stream) {
            stream->disconnectFromHost();
        }
    }
    m_streams.clear();
    if (m_server.isListening()) {
        m_server.close();
    }
    emit statusChanged();
}

QStringList WebRemote::addresses() const
{
    QStringList list;
    if (!m_server.isListening()) {
        return list;
    }
    for (const auto &address : QNetworkInterface::allAddresses()) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback()
                && !address.isLinkLocal()) {
            list << QString("http://%1:%2").arg(address.toString()).arg(m_port);
        }
    }
    return list;
}

void WebRemote::setViews(const QVariantList &views)
{
    if (m_views != views) {
        m_views = views;
        emit viewsChanged();
    }
}

void WebRemote::setCurrentView(const QString &id)
{
    if (m_currentView != id) {
        m_currentView = id;
        emit viewsChanged();
    }
}

void WebRemote::setSpatialActive(bool active)
{
    if (m_spatialActive != active) {
        m_spatialActive = active;
        emit spatialChanged();
    }
}

void WebRemote::setSpatialCount(int count)
{
    if (m_spatialCount != count) {
        m_spatialCount = count;
        emit spatialChanged();
    }
}

void WebRemote::setChart(int slot, QQuickItem *root, QObject *chart, QObject *meters)
{
    if (slot < 1 || slot > 3) {
        return;
    }
    m_charts[slot] = {root, chart, meters};
}

void WebRemote::clearChart(int slot, QQuickItem *root)
{
    if (slot < 1 || slot > 3) {
        return;
    }
    if (m_charts[slot].root == root) {
        m_charts[slot] = {};
    }
}

// ------------------------------------------------------------------ HTTP

void WebRemote::onNewConnection()
{
    while (auto *socket = m_server.nextPendingConnection()) {
        m_requests.insert(socket, {});
        connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
            m_requests.remove(socket);
            const int before = m_streams.size();
            m_streams.removeAll(socket);
            m_streams.removeAll(nullptr);
            if (before != m_streams.size()) {
                if (m_streams.isEmpty()) {
                    m_timer.stop();
                }
                emit statusChanged();
            }
            socket->deleteLater();
        });
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
            if (!m_requests.contains(socket)) {
                socket->readAll(); // a stream: nothing more to read
                return;
            }
            auto &buffer = m_requests[socket].buffer;
            buffer += socket->readAll();
            if (buffer.size() > 64 * 1024) {
                sendResponse(socket, 413, "text/plain", "too large");
                return;
            }
            const int headerEnd = buffer.indexOf("\r\n\r\n");
            if (headerEnd < 0) {
                return;
            }
            const auto lines = buffer.left(headerEnd).split('\n');
            const auto requestLine = lines.value(0).trimmed().split(' ');
            if (requestLine.size() < 2) {
                sendResponse(socket, 400, "text/plain", "bad request");
                return;
            }
            int contentLength = 0;
            for (int i = 1; i < lines.size(); ++i) {
                const auto line = lines[i].trimmed();
                const int colon = line.indexOf(':');
                if (colon > 0 && line.left(colon).trimmed().toLower() == "content-length") {
                    contentLength = line.mid(colon + 1).trimmed().toInt();
                }
            }
            if (buffer.size() < headerEnd + 4 + contentLength) {
                return; // wait for the body
            }
            const QByteArray body = buffer.mid(headerEnd + 4, contentLength);
            const QByteArray target = requestLine[1];
            const int q = target.indexOf('?');
            const QByteArray path = q < 0 ? target : target.left(q);
            QHash<QByteArray, QByteArray> query;
            if (q >= 0) {
                for (const auto &pair : target.mid(q + 1).split('&')) {
                    const int eq = pair.indexOf('=');
                    if (eq > 0) {
                        query.insert(pair.left(eq), QByteArray::fromPercentEncoding(pair.mid(eq + 1)));
                    }
                }
            }
            m_requests.remove(socket);
            handleRequest(socket, requestLine[0], path, query, body);
        });
    }
}

void WebRemote::sendResponse(QTcpSocket *socket, int status, const QByteArray &type, const QByteArray &body)
{
    static const QHash<int, QByteArray> reasons {
        {200, "OK"}, {204, "No Content"}, {400, "Bad Request"}, {401, "Unauthorized"}, {404, "Not Found"},
        {413, "Payload Too Large"}, {429, "Too Many Requests"},
    };
    QByteArray response = "HTTP/1.1 " + QByteArray::number(status) + " " + reasons.value(status, "Error") + "\r\n";
    response += "Content-Type: " + type + "\r\n";
    response += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    response += "Cache-Control: no-cache\r\n";
    response += "Connection: close\r\n\r\n";
    response += body;
    m_requests.remove(socket);
    socket->write(response);
    socket->disconnectFromHost();
}

void WebRemote::serveFile(QTcpSocket *socket, const QString &path)
{
    QString name = path == "/" ? QString("/index.html") : path;
    if (name.contains("..")) {
        sendResponse(socket, 404, "text/plain", "not found");
        return;
    }
    QFile file(":/web" + name);
    if (!file.open(QIODevice::ReadOnly)) {
        sendResponse(socket, 404, "text/plain", "not found");
        return;
    }
    const QString suffix = name.section('.', -1);
    sendResponse(socket, 200, contentTypes().value(suffix, "application/octet-stream"), file.readAll());
}

bool WebRemote::checkPin(QTcpSocket *socket, const QString &pin)
{
    const QString address = socket->peerAddress().toString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    auto &failures = m_failures[address];
    while (!failures.isEmpty() && now - failures.first() > 60 * 1000) {
        failures.removeFirst();
    }
    if (failures.size() >= 10) {
        sendResponse(socket, 429, "application/json", R"({"error":"too many tries: wait a minute"})");
        return false;
    }
    if (pin != m_pin) {
        failures.append(now);
        sendResponse(socket, 401, "application/json", R"({"error":"wrong PIN"})");
        return false;
    }
    return true;
}

void WebRemote::handleRequest(QTcpSocket *socket, const QByteArray &method, const QByteArray &path,
                              const QHash<QByteArray, QByteArray> &query, const QByteArray &body)
{
    if (method == "GET" && path == "/events") {
        if (!checkPin(socket, QString::fromUtf8(query.value("pin")))) {
            return;
        }
        socket->write("HTTP/1.1 200 OK\r\n"
                      "Content-Type: text/event-stream\r\n"
                      "Cache-Control: no-cache\r\n"
                      "Connection: keep-alive\r\n\r\n"
                      "retry: 2000\n\n");
        socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        m_streams.append(socket);
        if (!m_timer.isActive()) {
            m_timer.start();
        }
        emit statusChanged();
        sendFrame();
        return;
    }
    if (method == "POST" && path == "/cmd") {
        const auto json = QJsonDocument::fromJson(body).object();
        if (!checkPin(socket, json.value("pin").toString())) {
            return;
        }
        const auto result = runCommand(json.value("cmd").toString(), json.value("args").toObject());
        sendResponse(socket, 200, "application/json", QJsonDocument(result).toJson(QJsonDocument::Compact));
        return;
    }
    if (method == "GET" && path == "/favicon.ico") {
        sendResponse(socket, 204, "text/plain", {});
        return;
    }
    if (method == "GET") {
        serveFile(socket, QString::fromUtf8(path));
        return;
    }
    sendResponse(socket, 404, "text/plain", "not found");
}

// ------------------------------------------------------------------ commands

QJsonObject WebRemote::runCommand(const QString &name, const QJsonObject &args)
{
    QJsonObject result {{"ok", true}};
    const QUuid id(args.value("id").toString());
    auto source = m_sourceList ? m_sourceList->findDeep(id) : Shared::Source{};

    if (name == "hello") {
        result["pin"] = true; // the PIN is right: the page goes on to open the stream
    } else if (name == "generator") {
        if (m_generator) {
            m_generator->setEnabled(args.value("enabled").toBool());
        }
    } else if (name == "generatorGain") {
        if (m_generator) {
            const float gain = m_generator->gain() + static_cast<float>(args.value("delta").toDouble());
            m_generator->setGain(std::max(-90.f, std::min(0.f, gain)));
        }
    } else if (name == "active" || name == "track" || name == "chartHidden") {
        if (!source) {
            return {{"ok", false}, {"error", tr("no such measurement")}};
        }
        const char *property = name == "active" ? "active" : (name == "track" ? "trackDelay" : "chartHidden");
        source->setProperty(property, args.value("value").toBool());
    } else if (name == "find") {
        if (!source || !source->property("estimated").isValid()) {
            return {{"ok", false}, {"error", tr("no such measurement")}};
        }
        source->setProperty("delay", source->property("estimated"));
    } else if (name == "logStart") {
        if (m_splLogger) {
            m_splLogger->start();
        }
    } else if (name == "logStop") {
        if (m_splLogger) {
            m_splLogger->stop();
        }
    } else if (name == "capture" || name == "captureAll" || name == "resetAverages"
               || name == "spatialStart" || name == "spatialStop" || name == "view") {
        // these use the app's own logic (naming, the spatial folder...): QML does them
        emit command(name, args.toVariantMap());
    } else {
        return {{"ok", false}, {"error", tr("unknown command")}};
    }
    return result;
}

// ------------------------------------------------------------------ state

void WebRemote::sendFrame()
{
    m_streams.removeAll(nullptr);
    if (m_streams.isEmpty()) {
        m_timer.stop();
        return;
    }
    const QByteArray frame = "data: " + QJsonDocument(state()).toJson(QJsonDocument::Compact) + "\n\n";
    for (auto &stream : m_streams) {
        // a slow or sleeping iPad: drop frames rather than pile them up
        if (stream && stream->state() == QAbstractSocket::ConnectedState && stream->bytesToWrite() < MAX_BACKLOG) {
            stream->write(frame);
        }
    }
}

QJsonObject WebRemote::state() const
{
    QJsonObject object;
    object["time"] = QDateTime::currentMSecsSinceEpoch();

    QJsonArray views;
    for (const auto &view : m_views) {
        views.append(QJsonObject::fromVariantMap(view.toMap()));
    }
    object["views"] = views;
    object["view"] = m_currentView;
    object["spatial"] = QJsonObject {{"active", m_spatialActive}, {"count", m_spatialCount}};
    object["generator"] = generatorState();
    object["sources"] = sourcesState();
    object["log"] = logState();

    QJsonArray charts;
    for (int slot = 1; slot <= 3; ++slot) {
        const auto &chart = m_charts[slot];
        if (chart.root && chart.chart && chart.root->isVisible()) {
            charts.append(chartState(slot, chart));
        }
    }
    object["charts"] = charts;
    return object;
}

QJsonObject WebRemote::generatorState() const
{
    if (!m_generator) {
        return {};
    }
    QJsonArray types;
    for (const auto &type : m_generator->property("types").toList()) {
        types.append(type.toString());
    }
    return {
        {"enabled", m_generator->getEnabled()},
        {"type", m_generator->getType()},
        {"types", types},
        {"gain", r1(m_generator->gain())},
    };
}

QJsonObject WebRemote::logState() const
{
    if (!m_splLogger) {
        return {};
    }
    QJsonObject windows;
    for (int minutes : {5, 10, 15}) {
        windows[QString::number(minutes)] = QJsonObject {
            {"now", num(m_splLogger->leqNow(minutes))},
            {"max", num(m_splLogger->leqMax(minutes))},
            {"partial", m_splLogger->partial(minutes)},
        };
    }
    return {
        {"running", m_splLogger->running()},
        {"hasData", m_splLogger->hasData()},
        {"source", m_splLogger->sourceName()},
        {"label", m_splLogger->weightingLabel()},
        {"curve", m_splLogger->curve()},
        {"peakCurve", m_splLogger->peakCurve()},
        {"level", num(m_splLogger->level())},
        {"maxPeak", num(m_splLogger->maxPeak())},
        {"maxLevel", num(m_splLogger->maxLevel())},
        {"leqTotal", num(m_splLogger->leqTotal())},
        {"elapsed", std::round(m_splLogger->elapsed())},
        {"limit", m_splLogger->limit()},
        {"limitWindow", m_splLogger->limitWindow()},
        {"windows", windows},
    };
}

QJsonArray WebRemote::sourcesState() const
{
    QJsonArray list;
    if (!m_sourceList) {
        return list;
    }
    std::function<void(SourceList *, const QString &)> walk = [&](SourceList * sources, const QString & group) {
        for (int i = 0; i < sources->size(); ++i) {
            auto source = sources->get(i);
            if (!source) {
                continue;
            }
            const QString kind = kindOf(source);
            QJsonObject item {
                {"id", source->uuid().toString(QUuid::WithoutBraces)},
                {"name", source->name()},
                {"color", source->color().name()},
                {"kind", kind},
                {"active", source->active()},
                {"hidden", source->chartHidden()},
                {"group", group},
            };
            if (kind == "Measurement") {
                const double rate = std::max(1u, source->sampleRate());
                item["delay"] = r2(1000.0 * source->property("delay").toDouble() / rate);
                item["estimated"] = r2(1000.0 * source->property("estimated").toDouble() / rate);
                item["track"] = source->property("trackDelay").toBool();
                item["trackState"] = source->property("trackState").toInt();
                item["gain"] = r1(source->property("gain").toDouble());
                item["level"] = num(source->property("level").toDouble());
                item["reference"] = num(source->property("referenceLevel").toDouble());
                item["chirp"] = source->property("chirpStatus").toString();
            } else if (source->property("gain").isValid()) {
                item["gain"] = r1(source->property("gain").toDouble());
            }
            list.append(item);
            if (auto folder = std::dynamic_pointer_cast<Source::Group>(source)) {
                walk(folder->sourceList(), source->name());
            }
        }
    };
    walk(m_sourceList, QString());
    return list;
}

void WebRemote::collectDrawn(SourceList *list, QObject *plotObject, std::vector<Shared::Source> &out) const
{
    auto *plot = qobject_cast<::Chart::Plot *>(plotObject);
    for (int i = 0; i < list->size(); ++i) {
        auto source = list->get(i);
        if (!source) {
            continue;
        }
        if (auto folder = std::dynamic_pointer_cast<Source::Group>(source)) {
            if (folder->active()) {
                collectDrawn(folder->sourceList(), plotObject, out);
            }
            continue;
        }
        if (!source->active() || source->chartHidden()) {
            continue;
        }
        if (plot && !plot->isSelected(source->uuid())) {
            continue;
        }
        out.push_back(source);
    }
}

QJsonObject WebRemote::chartState(int slot, const ChartSlot &slotData) const
{
    const QString type = slotData.chart->property("type").toString();
    QJsonObject object {{"slot", slot}, {"type", type}};
    auto *plot = qvariant_cast<QQuickItem *>(slotData.chart->property("plot"));

    if (type == "Numeric") {
        QJsonArray meters;
        auto *model = qobject_cast<MeterTableModel *>(slotData.meters.data());
        if (model) {
            object["rows"] = model->rows();
            object["columns"] = model->columns();
            for (int r = 0; r < model->rows(); ++r) {
                for (int c = 0; c < model->columns(); ++c) {
                    auto *meter = qobject_cast<::Chart::MeterPlot *>(
                                      model->data(model->index(r, c), MeterTableModel::MeterRole).value<QObject *>());
                    if (!meter) {
                        meters.append(QJsonObject{});
                        continue;
                    }
                    const QString value = meter->value();
                    bool ok = false;
                    const float v = value.toFloat(&ok);
                    QString color;
                    if (m_sourceList) {
                        if (auto source = m_sourceList->findDeep(meter->source())) {
                            color = source->color().name();
                        }
                    }
                    meters.append(QJsonObject {
                        {"title", meter->title()},
                        {"value", value},
                        {"source", meter->sourceName()},
                        {"color", color},
                        {"over", ok && v > meter->threshold()},
                    });
                }
            }
        }
        object["meters"] = meters;
        return object;
    }
    if (!plot) {
        return object; // Loudness, Clock, SPL Log...: the page handles these itself
    }

    const double xmin = plot->property("xmin").toDouble(), xmax = plot->property("xmax").toDouble();
    double ymin = plot->property("ymin").toDouble(), ymax = plot->property("ymax").toDouble();
    if (type == "Phase") {
        // the phase chart keeps its range in radians; the page works in degrees
        ymin = std::round(ymin * 180.0 / M_PI);
        ymax = std::round(ymax * 180.0 / M_PI);
    }
    object["xmin"] = xmin;
    object["xmax"] = xmax;
    object["ymin"] = ymin;
    object["ymax"] = ymax;
    unsigned int ppo = plot->property("pointsPerOctave").toUInt();
    object["ppo"] = static_cast<int>(ppo);
    //! "raw" (each FFT bin) is more points than the page needs: 1/48 octave bands of
    //! the bins' average, which looks like the raw line
    const bool raw = !ppo;
    if (raw) {
        ppo = 48;
    }

    std::vector<Shared::Source> drawn;
    if (m_sourceList) {
        collectDrawn(m_sourceList, plot, drawn);
    }

    QJsonArray series;
    auto addSeries = [&](const Shared::Source & source, const QJsonArray & x, const QJsonArray & y) {
        series.append(QJsonObject {
            {"id", source->uuid().toString(QUuid::WithoutBraces)},
            {"color", source->color().name()},
            {"x", x},
            {"y", y},
        });
    };

    if (type == "Spectrum" || type == "Spectrogram") {
        const bool spectrogram = type == "Spectrogram";
        const int scale = plot->property("scale").toInt();
        // the spectrograph works in dBFS (its min/mid/max too); the spectrum in SPL if set
        const float offset = !spectrogram && scale != 0 ? 140.f : 0.f;
        if (spectrogram) {
            object["min"] = plot->property("min").toInt();
            object["mid"] = plot->property("mid").toInt();
            object["max"] = plot->property("max").toInt();
            object["auto"] = plot->property("autoRange").toBool();
            object["span"] = plot->property("autoSpan").toInt();
            object["scheme"] = plot->property("colorScheme").toInt();
            object["smoothing"] = plot->property("timeSmoothing").toInt();
            // like the app: the spectrograph shows one measurement
            if (drawn.size() > 1) {
                drawn.resize(1);
            }
        } else {
            object["fill"] = plot->property("fill").toBool();
            object["mode"] = plot->property("mode").toInt();
        }
        for (const auto &source : drawn) {
            if (!source->frequencyDomainSize()) {
                continue;
            }
            QJsonArray x, y;
            float value = 0;
            Bands bands(source);
            source->lock();
            bands.iterate(ppo, [&](const unsigned int &i) {
                if (i == 0) {
                    return;
                }
                const float m = spectrogram ? source->rawModule(i) : source->module(i);
                value += m * m;
            }, [&](const float & start, const float & end, const unsigned int &count) {
                x.append(rf((start + end) / 2));
                if (raw && count) {
                    value /= count;
                }
                y.append(num(10 * std::log10(value) + offset));
                value = 0;
            });
            source->unlock();
            addSeries(source, x, y);
        }
    } else if (type == "Magnitude" || type == "Phase" || type == "Coherence") {
        const bool invert = plot->property("invert").toBool();
        const int rotate = plot->property("rotate").toInt();
        for (const auto &source : drawn) {
            if (!source->frequencyDomainSize()) {
                continue;
            }
            QJsonArray x, y;
            float value = 0;
            Complex phase {0, 0};
            unsigned int n = 0;
            Bands bands(source);
            source->lock();
            bands.iterate(ppo, [&](const unsigned int &i) {
                if (type == "Phase") {
                    phase += source->phase(i);
                } else if (type == "Magnitude") {
                    value += (invert ? -1.f : 1.f) * source->magnitude(i);
                } else {
                    value += source->coherence(i);
                }
                ++n;
            }, [&](const float & start, const float & end, const unsigned int &) {
                x.append(rf((start + end) / 2));
                if (type == "Phase") {
                    double degrees = std::atan2(phase.imag, phase.real) * 180.0 / M_PI + rotate;
                    // into the chart's window, as the app wraps it
                    while (degrees < ymin) {
                        degrees += 360;
                    }
                    while (degrees >= ymin + 360) {
                        degrees -= 360;
                    }
                    y.append(num(degrees));
                } else {
                    y.append(num(n ? value / n : NAN, type == "Coherence" ? r2 : r1));
                }
                value = 0;
                phase = {0, 0};
                n = 0;
            });
            source->unlock();
            addSeries(source, x, y);
        }
    } else if (type == "Impulse") {
        const int mode = plot->property("mode").toInt();
        const bool normalized = plot->property("normalized").toBool();
        object["mode"] = mode;
        constexpr int buckets = 600;
        for (const auto &source : drawn) {
            const unsigned int size = source->timeDomainSize();
            if (!size) {
                continue;
            }
            source->lock();
            float max = 1;
            if (normalized) {
                max = 0;
                for (unsigned int i = 0; i < size; ++i) {
                    max = std::max(max, std::abs(source->impulseValue(i)));
                }
                if (max <= 0) {
                    max = 1;
                }
            }
            const float dc = (source->impulseValue(0) + source->impulseValue(size - 1)) / 2 / max;
            // the loudest and quietest point in each slice of the visible time, so peaks aren't lost
            QJsonArray x, y;
            const double step = (xmax - xmin) / buckets;
            int bucket = -1;
            float lo = 0, hi = 0, tLo = 0, tHi = 0;
            auto flush = [&]() {
                if (bucket < 0) {
                    return;
                }
                if (tLo <= tHi) {
                    x.append(r2(tLo));
                    y.append(num(lo, r2));
                    x.append(r2(tHi));
                    y.append(num(hi, r2));
                } else {
                    x.append(r2(tHi));
                    y.append(num(hi, r2));
                    x.append(r2(tLo));
                    y.append(num(lo, r2));
                }
            };
            for (unsigned int i = 0; i < size; ++i) {
                const float t = source->impulseTime(i);
                if (t < xmin || t > xmax) {
                    continue;
                }
                float v = source->impulseValue(i) / max - dc;
                if (mode == 1) {
                    v = 10 * std::log10(v * v);
                }
                const int b = static_cast<int>((t - xmin) / step);
                if (b != bucket) {
                    flush();
                    bucket = b;
                    lo = hi = v;
                    tLo = tHi = t;
                } else {
                    if (v < lo) {
                        lo = v;
                        tLo = t;
                    }
                    if (v > hi) {
                        hi = v;
                        tHi = t;
                    }
                }
            }
            flush();
            source->unlock();
            addSeries(source, x, y);
        }
    }
    object["series"] = series;
    return object;
}

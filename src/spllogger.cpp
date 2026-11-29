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
#include "spllogger.h"

#include <QDir>
#include <QPainterPath>
#include <QPdfWriter>
#include <QPageSize>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTextStream>
#include <cmath>

#include "sourcelist.h"
#include "abstract/source.h"

namespace {
constexpr float SPL_OFFSET = 140.f;  //!< the same as the SPL meters
constexpr int TICK_MS = 100;

bool valid(float v)
{
    return std::isfinite(v);
}
float toDb(double energy)
{
    return energy > 0 ? static_cast<float>(10.0 * std::log10(energy)) : NAN;
}
double toEnergy(float db)
{
    return std::pow(10.0, db / 10.0);
}
QString db(float v, int precision = 1)
{
    return valid(v) ? QString::number(v, 'f', precision) : QStringLiteral("—");
}
int windowSlot(int minutes)
{
    for (int i = 0; i < 4; ++i) {
        if (SplLogger::WINDOWS[i] == minutes) {
            return i;
        }
    }
    return -1;
}
} // namespace

SplLogger::SplLogger(SourceList *sourceList, QObject *parent) : QObject(parent),
    m_sourceList(sourceList)
{
    loadSettings();
    m_timer.setInterval(TICK_MS);
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &SplLogger::tick);
}

SplLogger::~SplLogger()
{
    if (m_csv.isOpen()) {
        m_csv.close();
    }
}

void SplLogger::loadSettings()
{
    QSettings s;
    s.beginGroup("splLog");
    m_source = QUuid(s.value("source").toString());
    m_curve = Weighting::curveByName(s.value("curve", "A").toString());
    m_time = Meter::timeByName(s.value("time", "Fast").toString());
    m_peakCurve = Weighting::curveByName(s.value("peakCurve", "C").toString());
    m_limit = s.value("limit", 0).toInt();
    m_limitWindow = s.value("limitWindow", 15).toInt();
    if (windowSlot(m_limitWindow) < 0) {
        m_limitWindow = 15;
    }
}

void SplLogger::saveSettings() const
{
    QSettings s;
    s.beginGroup("splLog");
    s.setValue("source", m_source.toString());
    s.setValue("curve", curve());
    s.setValue("time", time());
    s.setValue("peakCurve", peakCurve());
    s.setValue("limit", m_limit);
    s.setValue("limitWindow", m_limitWindow);
}

void SplLogger::setSource(const QUuid &source)
{
    if (m_running || m_source == source) {
        return;
    }
    m_source = source;
    saveSettings();
    emit settingsChanged();
    emit updated();
}

QString SplLogger::curve() const
{
    return Weighting::curveName(m_curve);
}

void SplLogger::setCurve(const QString &curve)
{
    const auto c = Weighting::curveByName(curve);
    if (m_running || c == m_curve) {
        return;
    }
    m_curve = c;
    saveSettings();
    emit settingsChanged();
}

QString SplLogger::time() const
{
    return Meter::timeName(m_time);
}

void SplLogger::setTime(const QString &time)
{
    const auto t = Meter::timeByName(time);
    if (m_running || t == m_time) {
        return;
    }
    m_time = t;
    saveSettings();
    emit settingsChanged();
}

QString SplLogger::peakCurve() const
{
    return Weighting::curveName(m_peakCurve);
}

void SplLogger::setPeakCurve(const QString &curve)
{
    const auto c = Weighting::curveByName(curve);
    if (m_running || c == m_peakCurve) {
        return;
    }
    m_peakCurve = c;
    saveSettings();
    emit settingsChanged();
}

void SplLogger::setLimit(int limit)
{
    limit = std::max(0, std::min(160, limit));
    if (limit == m_limit) {
        return;
    }
    m_limit = limit;
    saveSettings();
    emit settingsChanged();
    emit updated();
}

void SplLogger::setLimitWindow(int minutes)
{
    if (windowSlot(minutes) < 0 || minutes == m_limitWindow) {
        return;
    }
    m_limitWindow = minutes;
    saveSettings();
    emit settingsChanged();
    emit updated();
}

QString SplLogger::sourceName() const
{
    if (!m_sourceName.isEmpty() && (m_running || hasData())) {
        return m_sourceName;
    }
    if (m_sourceList) {
        if (auto source = m_sourceList->findDeep(m_source)) {
            return source->name();
        }
    }
    return {};
}

QString SplLogger::weightingLabel() const
{
    // e.g. LAF / LCpeak, the way sound level meters label them
    return QString("L%1%2").arg(curve(), m_time == Meter::Fast ? "F" : "S");
}

qreal SplLogger::elapsed() const
{
    if (!m_started.isValid()) {
        return 0;
    }
    const auto end = m_running ? QDateTime::currentDateTime() : m_stopped;
    return m_started.msecsTo(end) / 1000.0;
}

void SplLogger::start()
{
    if (m_running) {
        return;
    }
    if (m_sourceList && !m_sourceList->findDeep(m_source)) {
        m_source = m_sourceList->firstSource();
    }
    m_records.clear();
    m_energySum.assign(1, 0.0);
    m_validSum.assign(1, 0);
    for (auto &w : m_windows) {
        w = {};
    }
    m_energy = 0;
    m_count = 0;
    m_secondMax = m_secondPeak = NAN;
    m_level = m_maxPeak = m_maxLevel = NAN;
    m_sourceName = sourceName();
    m_started = QDateTime::currentDateTime();
    m_stopped = {};
    m_secondTimer.start();

    // a running copy on disk, in case the app or the computer falls over mid-show
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/SPL logs";
    QDir().mkpath(folder);
    m_csv.setFileName(folder + "/" + suggestedName("csv"));
    if (m_csv.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QTextStream out(&m_csv);
        out << "# Open Sound Meter SPL log, " << m_sourceName << ", " << weightingLabel()
            << ", peak L" << peakCurve() << "peak\n";
        out << "time,Leq 1s,max " << weightingLabel() << ",L" << peakCurve() << "peak,Leq " << m_limitWindow << " min\n";
        out.flush();
    }

    m_running = true;
    m_timer.start();
    saveSettings();
    emit runningChanged();
    emit updated();
}

void SplLogger::stop()
{
    if (!m_running) {
        return;
    }
    m_timer.stop();
    if (m_count > 0) {
        pushRecord(QDateTime::currentMSecsSinceEpoch());
    }
    m_running = false;
    m_stopped = QDateTime::currentDateTime();
    if (m_csv.isOpen()) {
        m_csv.close();
    }
    emit runningChanged();
    emit updated();
}

void SplLogger::tick()
{
    Shared::Source source = m_sourceList ? m_sourceList->findDeep(m_source) : Shared::Source{};
    if (source && source->active()) {
        const float fast = source->level(m_curve, Meter::Fast) + SPL_OFFSET;
        const float weighted = m_time == Meter::Fast ? fast : source->level(m_curve, m_time) + SPL_OFFSET;
        const float peak = source->peak(m_peakCurve, Meter::Fast) + SPL_OFFSET;
        if (valid(fast) && fast > 0.f) {
            m_energy += toEnergy(fast);
            ++m_count;
        }
        if (valid(weighted) && weighted > 0.f) {
            m_level = weighted;
            m_secondMax = valid(m_secondMax) ? std::max(m_secondMax, weighted) : weighted;
        }
        if (valid(peak) && peak > 0.f) {
            m_secondPeak = valid(m_secondPeak) ? std::max(m_secondPeak, peak) : peak;
        }
    } else {
        m_level = NAN;
    }

    if (m_secondTimer.elapsed() >= 1000) {
        m_secondTimer.restart();
        pushRecord(QDateTime::currentMSecsSinceEpoch());
    }
}

void SplLogger::pushRecord(qint64 ms)
{
    Record r {ms, m_count ? toDb(m_energy / m_count) : NAN, m_secondMax, m_secondPeak};
    m_energy = 0;
    m_count = 0;
    m_secondMax = m_secondPeak = NAN;

    m_records.push_back(r);
    const bool ok = valid(r.leq);
    m_energySum.push_back(m_energySum.back() + (ok ? toEnergy(r.leq) : 0.0));
    m_validSum.push_back(m_validSum.back() + (ok ? 1 : 0));

    if (valid(r.peak)) {
        m_maxPeak = valid(m_maxPeak) ? std::max(m_maxPeak, r.peak) : r.peak;
    }
    if (valid(r.max)) {
        m_maxLevel = valid(m_maxLevel) ? std::max(m_maxLevel, r.max) : r.max;
    }

    // the loudest complete window so far, for each length
    const std::size_t n = m_records.size();
    for (int i = 0; i < 4; ++i) {
        const std::size_t len = static_cast<std::size_t>(WINDOWS[i]) * 60;
        const std::size_t from = n > len ? n - len : 0;
        const float leq = leqBetween(from, n);
        if (!valid(leq)) {
            continue;
        }
        // until the log is that long, the "max" is simply the Leq so far
        if (n <= len || !valid(m_windows[i].max) || leq > m_windows[i].max) {
            m_windows[i].max = leq;
            m_windows[i].maxAt = ms;
        }
    }
    writeCsvLine(r, leqNow(m_limitWindow));
    emit updated();
}

void SplLogger::writeCsvLine(const Record &r, float rolling)
{
    if (!m_csv.isOpen()) {
        return;
    }
    QTextStream out(&m_csv);
    out << QDateTime::fromMSecsSinceEpoch(r.ms).toString("yyyy-MM-dd HH:mm:ss") << ","
        << (valid(r.leq) ? QString::number(r.leq, 'f', 1) : QString()) << ","
        << (valid(r.max) ? QString::number(r.max, 'f', 1) : QString()) << ","
        << (valid(r.peak) ? QString::number(r.peak, 'f', 1) : QString()) << ","
        << (valid(rolling) ? QString::number(rolling, 'f', 1) : QString()) << "\n";
    out.flush();
}

float SplLogger::leqBetween(std::size_t from, std::size_t to) const
{
    if (to <= from || to >= m_energySum.size()) {
        return NAN;
    }
    const int count = m_validSum[to] - m_validSum[from];
    if (count <= 0) {
        return NAN;
    }
    return toDb((m_energySum[to] - m_energySum[from]) / count);
}

qreal SplLogger::leqTotal() const
{
    return leqBetween(0, m_records.size());
}

qreal SplLogger::leqNow(int minutes) const
{
    const std::size_t n = m_records.size();
    const std::size_t len = static_cast<std::size_t>(minutes) * 60;
    return leqBetween(n > len ? n - len : 0, n);
}

qreal SplLogger::leqMax(int minutes) const
{
    const int slot = windowSlot(minutes);
    return slot < 0 ? NAN : m_windows[slot].max;
}

QDateTime SplLogger::leqMaxAt(int minutes) const
{
    const int slot = windowSlot(minutes);
    if (slot < 0 || !m_windows[slot].maxAt) {
        return {};
    }
    return QDateTime::fromMSecsSinceEpoch(m_windows[slot].maxAt);
}

bool SplLogger::partial(int minutes) const
{
    return m_records.size() < static_cast<std::size_t>(minutes) * 60;
}

QString SplLogger::suggestedName(const QString &suffix) const
{
    const auto when = m_started.isValid() ? m_started : QDateTime::currentDateTime();
    return "SPL log " + when.toString("yyyy-MM-dd HHmm") + "." + suffix;
}

QString SplLogger::title() const
{
    return tr("SPL log");
}

bool SplLogger::saveCsv(const QUrl &url) const
{
    QSaveFile file(url.isLocalFile() ? url.toLocalFile() : url.toString());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    QTextStream out(&file);
    out << "time,Leq 1s,max " << weightingLabel() << ",L" << peakCurve() << "peak,Leq " << m_limitWindow << " min\n";
    const std::size_t len = static_cast<std::size_t>(m_limitWindow) * 60;
    for (std::size_t i = 0; i < m_records.size(); ++i) {
        const auto &r = m_records[i];
        const float rolling = leqBetween(i + 1 > len ? i + 1 - len : 0, i + 1);
        out << QDateTime::fromMSecsSinceEpoch(r.ms).toString("yyyy-MM-dd HH:mm:ss") << ","
            << (valid(r.leq) ? QString::number(r.leq, 'f', 1) : QString()) << ","
            << (valid(r.max) ? QString::number(r.max, 'f', 1) : QString()) << ","
            << (valid(r.peak) ? QString::number(r.peak, 'f', 1) : QString()) << ","
            << (valid(rolling) ? QString::number(rolling, 'f', 1) : QString()) << "\n";
    }
    out.flush();
    return file.commit();
}

void SplLogger::paintGraph(QPainter &painter, const QRectF &area, bool dark, qreal scale) const
{
    const QColor background = dark ? QColor("#111113") : QColor(Qt::white);
    const QColor grid = dark ? QColor("#2c2c30") : QColor("#dddddd");
    const QColor text = dark ? QColor("#bdbdbd") : QColor("#424242");
    const QColor leqColor = QColor("#29B6F6");
    const QColor rollingColor = dark ? QColor("#FFFFFF") : QColor("#212121");
    const QColor peakColor = QColor("#FF9800");
    const QColor limitColor = QColor("#F44336");

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(area, background);

    QFont font = painter.font();
    font.setPixelSize(static_cast<int>(11 * scale));
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    const qreal left = metrics.horizontalAdvance("000 dB") + 8 * scale;
    const qreal bottom = metrics.height() + 8 * scale;
    const QRectF plot(area.left() + left, area.top() + 8 * scale,
                      area.width() - left - 12 * scale, area.height() - bottom - 8 * scale);
    if (plot.width() < 20 || plot.height() < 20) {
        painter.restore();
        return;
    }

    // time range: the log, at least a minute
    qint64 t0 = m_started.isValid() ? m_started.toMSecsSinceEpoch() : QDateTime::currentMSecsSinceEpoch();
    qint64 t1 = m_records.empty() ? t0 : m_records.back().ms;
    if (m_running) {
        t1 = std::max(t1, QDateTime::currentMSecsSinceEpoch());
    }
    t1 = std::max(t1, t0 + 60 * 1000);

    // level range: from the quietest Leq to the loudest peak, in 10 dB steps
    float lo = 1000, hi = -1000;
    for (const auto &r : m_records) {
        if (valid(r.leq)) {
            lo = std::min(lo, r.leq);
            hi = std::max(hi, r.leq);
        }
        if (valid(r.peak)) {
            hi = std::max(hi, r.peak);
        }
        if (valid(r.max)) {
            hi = std::max(hi, r.max);
        }
    }
    if (m_limit > 0) {
        lo = std::min(lo, static_cast<float>(m_limit));
        hi = std::max(hi, static_cast<float>(m_limit));
    }
    if (hi < lo) {
        lo = 40;
        hi = 110;
    }
    lo = std::floor((lo - 5) / 10) * 10;
    hi = std::ceil((hi + 3) / 10) * 10;
    if (hi - lo < 30) {
        hi = lo + 30;
    }

    auto x = [&](qint64 ms) {
        return plot.left() + plot.width() * static_cast<qreal>(ms - t0) / static_cast<qreal>(t1 - t0);
    };
    auto y = [&](float v) {
        return plot.bottom() - plot.height() * (v - lo) / (hi - lo);
    };

    // grid: every 10 dB, and a sensible time step
    painter.setPen(QPen(grid, 1 * scale));
    painter.setFont(font);
    for (float v = lo; v <= hi + 0.1f; v += 10) {
        const qreal yy = y(v);
        painter.setPen(QPen(grid, 1 * scale));
        painter.drawLine(QPointF(plot.left(), yy), QPointF(plot.right(), yy));
        painter.setPen(text);
        painter.drawText(QRectF(area.left(), yy - metrics.height() / 2, left - 6 * scale, metrics.height()),
                         Qt::AlignRight | Qt::AlignVCenter, QString::number(v, 'f', 0) + " dB");
    }
    const qint64 span = t1 - t0;
    const qint64 steps[] = {10, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200, 10800, 21600};
    qint64 step = steps[0] * 1000;
    for (auto s : steps) {
        step = s * 1000;
        if (span / step <= 8) {
            break;
        }
    }
    const QString format = step < 60000 ? "HH:mm:ss" : "HH:mm";
    // line up on whole minutes/hours of the clock
    const qint64 offset = QDateTime::fromMSecsSinceEpoch(t0).offsetFromUtc() * 1000ll;
    for (qint64 t = ((t0 + offset) / step + 1) * step - offset; t < t1; t += step) {
        const qreal xx = x(t);
        painter.setPen(QPen(grid, 1 * scale));
        painter.drawLine(QPointF(xx, plot.top()), QPointF(xx, plot.bottom()));
        painter.setPen(text);
        const QString label = QDateTime::fromMSecsSinceEpoch(t).toString(format);
        const qreal w = metrics.horizontalAdvance(label);
        painter.drawText(QRectF(xx - w / 2 - 2, plot.bottom() + 4 * scale, w + 4, metrics.height()),
                         Qt::AlignCenter, label);
    }
    painter.setPen(QPen(grid.lighter(dark ? 160 : 90), 1 * scale));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(plot);

    painter.setClipRect(plot);

    // one point per pixel column at most: long logs keep the loudest of each column
    const int columns = std::max(1, static_cast<int>(plot.width()));
    const std::size_t n = m_records.size();
    const std::size_t per = std::max<std::size_t>(1, n / static_cast<std::size_t>(columns));

    auto drawSeries = [&](auto value, const QColor &color, qreal width) {
        QPainterPath path;
        bool open = false;
        for (std::size_t i = 0; i < n; i += per) {
            float v = NAN;
            for (std::size_t k = i; k < std::min(n, i + per); ++k) {
                const float c = value(k);
                if (valid(c)) {
                    v = valid(v) ? std::max(v, c) : c;
                }
            }
            if (!valid(v)) {
                open = false;
                continue;
            }
            const QPointF p(x(m_records[std::min(n - 1, i + per - 1)].ms), y(v));
            if (open) {
                path.lineTo(p);
            } else {
                path.moveTo(p);
                open = true;
            }
        }
        painter.setPen(QPen(color, width * scale, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(path);
    };

    QColor faintPeak = peakColor;
    faintPeak.setAlphaF(0.55);
    drawSeries([&](std::size_t k) {
        return m_records[k].peak;
    }, faintPeak, 1);
    drawSeries([&](std::size_t k) {
        return m_records[k].leq;
    }, leqColor, 1.2);
    const std::size_t len = static_cast<std::size_t>(m_limitWindow) * 60;
    drawSeries([&](std::size_t k) {
        return leqBetween(k + 1 > len ? k + 1 - len : 0, k + 1);
    }, rollingColor, 2.2);

    if (m_limit > 0) {
        painter.setPen(QPen(limitColor, 1.5 * scale, Qt::DashLine));
        painter.drawLine(QPointF(plot.left(), y(m_limit)), QPointF(plot.right(), y(m_limit)));
    }
    painter.setClipping(false);

    // legend
    struct Item {
        QColor color;
        QString name;
    };
    const QString windowName = QString("Leq %1 min").arg(m_limitWindow);
    std::vector<Item> legend {
        {leqColor, "Leq 1 s (L" + curve() + "eq)"},
        {rollingColor, windowName},
        {peakColor, "L" + peakCurve() + "peak"},
    };
    if (m_limit > 0) {
        legend.push_back({limitColor, QString("limit %1 dB").arg(m_limit)});
    }
    qreal lx = plot.left() + 8 * scale;
    const qreal ly = plot.top() + 6 * scale;
    for (const auto &item : legend) {
        painter.setPen(QPen(item.color, 3 * scale));
        painter.drawLine(QPointF(lx, ly + metrics.height() / 2), QPointF(lx + 14 * scale, ly + metrics.height() / 2));
        painter.setPen(text);
        const qreal w = metrics.horizontalAdvance(item.name);
        painter.drawText(QRectF(lx + 18 * scale, ly, w + 4, metrics.height()), Qt::AlignVCenter, item.name);
        lx += 18 * scale + w + 16 * scale;
    }
    painter.restore();
}

bool SplLogger::savePdf(const QUrl &url, const QString &userTitle, const QString &notes) const
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QPdfWriter writer(path);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageOrientation(QPageLayout::Landscape);
    writer.setPageMargins(QMarginsF(12, 12, 12, 12), QPageLayout::Millimeter);
    writer.setResolution(300);
    writer.setTitle(userTitle.isEmpty() ? title() : userTitle);
    writer.setCreator("Open Sound Meter");

    QPainter painter;
    if (!painter.begin(&writer)) {
        return false;
    }
    const qreal scale = writer.resolution() / 96.0;   // 96 dpi screen pixels to page pixels
    const QRectF page(0, 0, writer.width(), writer.height());

    QFont font("Roboto");
    font.setPixelSize(static_cast<int>(20 * scale));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(Qt::black);
    qreal top = 0;
    const QString heading = userTitle.isEmpty() ? title() : userTitle;
    painter.drawText(QRectF(0, top, page.width(), 30 * scale), Qt::AlignLeft | Qt::AlignVCenter, heading);
    top += 32 * scale;

    font.setBold(false);
    font.setPixelSize(static_cast<int>(11 * scale));
    painter.setFont(font);
    const QString end = m_running ? tr("still logging at %1").arg(QDateTime::currentDateTime().toString("HH:mm:ss"))
                                  : m_stopped.toString("dd MMM yyyy HH:mm:ss");
    const qint64 seconds = static_cast<qint64>(elapsed());
    const QString duration = QString("%1:%2:%3").arg(seconds / 3600).arg((seconds / 60) % 60, 2, 10, QChar('0'))
                             .arg(seconds % 60, 2, 10, QChar('0'));
    const QString info = tr("Measurement: %1    Level: %2 (%3-weighted, %4)    Peak: L%5peak\n"
                            "Start: %6    End: %7    Duration: %8")
                         .arg(m_sourceName.isEmpty() ? tr("(none)") : m_sourceName, weightingLabel(), curve(),
                              time().toLower(), peakCurve(), m_started.toString("dd MMM yyyy HH:mm:ss"), end, duration);
    painter.setPen(QColor("#424242"));
    painter.drawText(QRectF(0, top, page.width(), 34 * scale), Qt::AlignLeft | Qt::AlignTop, info);
    top += 38 * scale;

    // summary boxes
    struct Figure {
        QString name, value, detail;
        bool over;
    };
    auto windowFigure = [&](int minutes) {
        const float v = leqMax(minutes);
        const auto at = leqMaxAt(minutes);
        QString detail = partial(minutes) ? tr("log shorter than %1 min").arg(minutes)
                                          : tr("window ending %1").arg(at.toString("HH:mm:ss"));
        return Figure {tr("Max L%1eq %2 min").arg(curve()).arg(minutes), db(v) + " dB", detail,
                       m_limit > 0 && minutes == m_limitWindow && valid(v) && v > m_limit};
    };
    std::vector<Figure> figures {
        {tr("Max L%1peak").arg(peakCurve()), db(m_maxPeak) + " dB", tr("highest peak"), false},
        {tr("Max %1").arg(weightingLabel()), db(m_maxLevel) + " dB", tr("loudest %1 level").arg(time().toLower()), false},
        windowFigure(5),
        windowFigure(10),
        windowFigure(15),
        {tr("L%1eq whole log").arg(curve()), db(leqTotal()) + " dB", duration, false},
    };
    const qreal gap = 8 * scale;
    const qreal boxWidth = (page.width() - gap * (figures.size() - 1)) / figures.size();
    const qreal boxHeight = 62 * scale;
    for (std::size_t i = 0; i < figures.size(); ++i) {
        const QRectF box(i * (boxWidth + gap), top, boxWidth, boxHeight);
        painter.setPen(QPen(figures[i].over ? QColor("#F44336") : QColor("#BDBDBD"), 1 * scale));
        painter.setBrush(figures[i].over ? QColor("#FFEBEE") : QColor("#F5F5F5"));
        painter.drawRoundedRect(box, 4 * scale, 4 * scale);
        font.setPixelSize(static_cast<int>(10 * scale));
        font.setBold(false);
        painter.setFont(font);
        painter.setPen(QColor("#616161"));
        painter.drawText(box.adjusted(6 * scale, 4 * scale, -6 * scale, 0), Qt::AlignTop | Qt::AlignHCenter,
                         figures[i].name);
        font.setPixelSize(static_cast<int>(22 * scale));
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(figures[i].over ? QColor("#C62828") : Qt::black);
        painter.drawText(box, Qt::AlignCenter, figures[i].value);
        font.setPixelSize(static_cast<int>(9 * scale));
        font.setBold(false);
        painter.setFont(font);
        painter.setPen(QColor("#757575"));
        painter.drawText(box.adjusted(4 * scale, 0, -4 * scale, -4 * scale), Qt::AlignBottom | Qt::AlignHCenter,
                         figures[i].detail);
    }
    top += boxHeight + 12 * scale;

    qreal footer = 28 * scale;
    if (!notes.isEmpty()) {
        footer += 30 * scale;
    }
    painter.setFont(font);
    paintGraph(painter, QRectF(0, top, page.width(), page.height() - top - footer), false, scale);

    font.setPixelSize(static_cast<int>(9 * scale));
    painter.setFont(font);
    painter.setPen(QColor("#757575"));
    qreal y = page.height() - footer + 6 * scale;
    if (!notes.isEmpty()) {
        painter.setPen(QColor("#212121"));
        font.setPixelSize(static_cast<int>(10 * scale));
        painter.setFont(font);
        painter.drawText(QRectF(0, y, page.width(), 28 * scale), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, notes);
        y += 30 * scale;
        font.setPixelSize(static_cast<int>(9 * scale));
        painter.setFont(font);
        painter.setPen(QColor("#757575"));
    }
    QString limitText;
    if (m_limit > 0) {
        limitText = tr("Limit: %1 dB L%2eq over %3 min.  ").arg(m_limit).arg(curve()).arg(m_limitWindow);
    }
    painter.drawText(QRectF(0, y, page.width(), 20 * scale), Qt::AlignLeft | Qt::AlignTop,
                     limitText + tr("Levels as shown on Open Sound Meter's SPL meters (calibrated by the measurement's gain). "
                                    "Leq values are energy averages of the fast level, logged once a second. "
                                    "Made %1.").arg(QDateTime::currentDateTime().toString("dd MMM yyyy HH:mm")));
    painter.end();
    return true;
}

// ------------------------------------------------------------------ graph item

SplLogGraph::SplLogGraph(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    setOpaquePainting(true);
}

void SplLogGraph::setLogger(SplLogger *logger)
{
    if (m_logger == logger) {
        return;
    }
    disconnect(m_connection);
    m_logger = logger;
    if (m_logger) {
        m_connection = connect(m_logger, &SplLogger::updated, this, [this]() {
            update();
        });
    }
    emit loggerChanged();
    update();
}

void SplLogGraph::setDark(bool dark)
{
    if (m_dark == dark) {
        return;
    }
    m_dark = dark;
    emit darkChanged();
    update();
}

void SplLogGraph::paint(QPainter *painter)
{
    const QRectF area(0, 0, width(), height());
    if (!m_logger) {
        painter->fillRect(area, m_dark ? QColor("#111113") : QColor(Qt::white));
        return;
    }
    m_logger->paintGraph(*painter, area, m_dark);
}

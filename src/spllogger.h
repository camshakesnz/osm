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
#ifndef SPLLOGGER_H
#define SPLLOGGER_H

#include <QObject>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QPainter>
#include <QQuickPaintedItem>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <vector>

#include "math/meter.h"
#include "math/weighting.h"

class SourceList;

/**
 * SPL logging: reads one measurement's level ten times a second, keeps a record
 * per second (Leq, max, peak) for as long as it runs, and keeps the figures people
 * get asked for: the loudest Leq over any 5, 10 or 15 minutes and the highest peak.
 * Runs on its own, whichever charts are showing. Levels are the same as the SPL
 * meters show (dBFS + 140, so the measurement's gain is the calibration).
 * While logging it also writes a CSV to the app data folder, so a crash loses nothing.
 */
class SplLogger : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(bool hasData READ hasData NOTIFY updated)
    Q_PROPERTY(QUuid source READ source WRITE setSource NOTIFY settingsChanged)
    Q_PROPERTY(QString curve READ curve WRITE setCurve NOTIFY settingsChanged)
    Q_PROPERTY(QString time READ time WRITE setTime NOTIFY settingsChanged)
    Q_PROPERTY(QString peakCurve READ peakCurve WRITE setPeakCurve NOTIFY settingsChanged)
    //! 0 = no limit
    Q_PROPERTY(int limit READ limit WRITE setLimit NOTIFY settingsChanged)
    //! minutes: 1, 5, 10 or 15; the Leq the limit applies to
    Q_PROPERTY(int limitWindow READ limitWindow WRITE setLimitWindow NOTIFY settingsChanged)
    Q_PROPERTY(QString sourceName READ sourceName NOTIFY updated)
    Q_PROPERTY(QString csvPath READ csvPath NOTIFY runningChanged)

    // live figures (dB SPL; NaN when there is nothing yet)
    Q_PROPERTY(qreal level READ level NOTIFY updated)
    Q_PROPERTY(qreal elapsed READ elapsed NOTIFY updated)          //!< seconds
    Q_PROPERTY(QDateTime started READ started NOTIFY updated)
    Q_PROPERTY(QDateTime stopped READ stopped NOTIFY updated)
    Q_PROPERTY(qreal maxPeak READ maxPeak NOTIFY updated)
    Q_PROPERTY(qreal maxLevel READ maxLevel NOTIFY updated)
    Q_PROPERTY(qreal leqTotal READ leqTotal NOTIFY updated)

public:
    struct Record {
        qint64 ms;      //!< since epoch, end of the second
        float leq;      //!< energy mean of the fast level over the second (NaN = no data)
        float max;      //!< loudest time-weighted level in the second
        float peak;     //!< highest peak in the second
    };
    static constexpr int WINDOWS[] = {1, 5, 10, 15}; //!< minutes

    explicit SplLogger(SourceList *sourceList, QObject *parent = nullptr);
    ~SplLogger() override;

    bool running() const { return m_running; }
    bool hasData() const { return !m_records.empty(); }

    QUuid source() const { return m_source; }
    void setSource(const QUuid &source);
    QString curve() const;
    void setCurve(const QString &curve);
    QString time() const;
    void setTime(const QString &time);
    QString peakCurve() const;
    void setPeakCurve(const QString &curve);
    int limit() const { return m_limit; }
    void setLimit(int limit);
    int limitWindow() const { return m_limitWindow; }
    void setLimitWindow(int minutes);
    QString sourceName() const;
    QString csvPath() const { return m_csv.fileName(); }

    qreal level() const { return m_level; }
    qreal elapsed() const;
    QDateTime started() const { return m_started; }
    QDateTime stopped() const { return m_stopped; }
    qreal maxPeak() const { return m_maxPeak; }
    qreal maxLevel() const { return m_maxLevel; }
    qreal leqTotal() const;

    //! Leq over the last `minutes` (or since the start, if shorter)
    Q_INVOKABLE qreal leqNow(int minutes) const;
    //! the loudest Leq over any `minutes` in the log (since the start, if the log is shorter)
    Q_INVOKABLE qreal leqMax(int minutes) const;
    //! when that loudest window ended
    Q_INVOKABLE QDateTime leqMaxAt(int minutes) const;
    //! true when the log is shorter than `minutes` (the max is "so far")
    Q_INVOKABLE bool partial(int minutes) const;
    Q_INVOKABLE QString weightingLabel() const;
    Q_INVOKABLE QStringList availableCurves() const { return {"A", "C", "Z"}; }
    Q_INVOKABLE QStringList availableTimes() const { return {"Fast", "Slow"}; }

    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE bool savePdf(const QUrl &url, const QString &title = {}, const QString &notes = {}) const;
    Q_INVOKABLE bool saveCsv(const QUrl &url) const;
    Q_INVOKABLE QString suggestedName(const QString &suffix) const;

    const std::vector<Record> &records() const { return m_records; }

    //! draws the log: per-second Leq, rolling Leq for the limit window, peaks, limit
    void paintGraph(QPainter &painter, const QRectF &rect, bool dark, qreal scale = 1) const;

signals:
    void runningChanged();
    void settingsChanged();
    void updated();

private slots:
    void tick();

private:
    struct Window {
        float max = NAN;
        qint64 maxAt = 0;
    };
    void pushRecord(qint64 ms);
    void writeCsvLine(const Record &r, float rolling);
    void loadSettings();
    void saveSettings() const;
    float leqBetween(std::size_t from, std::size_t to) const; //!< records [from, to)
    std::size_t windowIndex(int minutes) const;
    QString title() const;

    SourceList *m_sourceList;
    QTimer m_timer;
    QElapsedTimer m_secondTimer;
    bool m_running = false;

    QUuid m_source;
    Weighting::Curve m_curve = Weighting::A;
    Meter::Time m_time = Meter::Fast;
    Weighting::Curve m_peakCurve = Weighting::C;
    int m_limit = 0;
    int m_limitWindow = 15;
    QString m_sourceName;

    // the second being collected
    double m_energy = 0;
    int m_count = 0;
    float m_secondMax = NAN, m_secondPeak = NAN;

    std::vector<Record> m_records;
    std::vector<double> m_energySum;   //!< prefix sums over records (energy)
    std::vector<int> m_validSum;       //!< prefix counts of records with data
    Window m_windows[4];

    QDateTime m_started, m_stopped;
    float m_level = NAN, m_maxPeak = NAN, m_maxLevel = NAN;
    QFile m_csv;
};

//! the live graph in the SPL Log chart
class SplLogGraph : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(SplLogger *logger READ logger WRITE setLogger NOTIFY loggerChanged)
    Q_PROPERTY(bool dark READ dark WRITE setDark NOTIFY darkChanged)

public:
    explicit SplLogGraph(QQuickItem *parent = nullptr);
    void paint(QPainter *painter) override;

    SplLogger *logger() const { return m_logger; }
    void setLogger(SplLogger *logger);
    bool dark() const { return m_dark; }
    void setDark(bool dark);

signals:
    void loggerChanged();
    void darkChanged();

private:
    SplLogger *m_logger = nullptr;
    bool m_dark = true;
    QMetaObject::Connection m_connection;
};

#endif // SPLLOGGER_H

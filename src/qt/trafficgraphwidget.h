// Copyright (c) 2011-2020 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_TRAFFICGRAPHWIDGET_H
#define BITCOIN_QT_TRAFFICGRAPHWIDGET_H

#include <QElapsedTimer>
#include <QWidget>
#include <QQueue>

class ClientModel;

QT_BEGIN_NAMESPACE
class QHideEvent;
class QPaintEvent;
class QPainterPath;
class QShowEvent;
class QTimer;
QT_END_NAMESPACE

class TrafficGraphWidget : public QWidget
{
    Q_OBJECT

public:
    explicit TrafficGraphWidget(QWidget *parent = nullptr);
    void setClientModel(ClientModel *model);
    int getGraphRangeMins() const;

protected:
    void paintEvent(QPaintEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

public Q_SLOTS:
    void updateRates();
    void setGraphRangeMins(int mins);
    void clear();

private:
    void paintPath(QPainterPath &path, const QQueue<float> &samples) const;
    /** x coordinate of a point in time, measured back from the right edge (nAnchorMs) */
    float timeToX(qint64 time_ms) const;
    /** Milliseconds it takes the graph to scroll by one pixel */
    int scrollIntervalMs() const;

    /** Takes a sample every range / DESIRED_SAMPLES */
    QTimer *timer;
    /** Repaints the graph as it scrolls, while it is visible */
    QTimer *scrollTimer;
    float fMax;
    int nMins;
    QQueue<float> vSamplesIn;
    QQueue<float> vSamplesOut;
    /** Wall-clock time (ms since epoch) at which each sample was taken, newest first */
    QQueue<qint64> vSampleTimes;
    /** Wall-clock time at the right edge of the graph: the time of the current paint */
    qint64 nAnchorMs;
    /** Time since the previous sample, used to turn byte counts into rates */
    QElapsedTimer sampleClock;
    quint64 nLastBytesIn;
    quint64 nLastBytesOut;
    ClientModel *clientModel;
};

#endif // BITCOIN_QT_TRAFFICGRAPHWIDGET_H

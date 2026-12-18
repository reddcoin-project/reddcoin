// Copyright (c) 2026 The Reddcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_TEST_TRAFFICGRAPHTESTS_H
#define BITCOIN_QT_TEST_TRAFFICGRAPHTESTS_H

#include <QObject>
#include <QTest>

/**
 * The network traffic graph of the debug window.
 *
 * Most of these check the TrafficGraph functions with fixed times, so they do
 * not depend on the clock or the machine's timezone. The last two draw the
 * widget off screen with a fixed clock and check that paintEvent() puts the
 * time lines and the traffic where those functions say.
 */
class TrafficGraphTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void timeLinesSitAtTheirTime();
    void timeLineAndSampleOfTheSameTimeShareAnX();
    void noTimeLineLeftOfTheGraph();
    void timeLinesAndSamplesScrollTogether();
    void rateIsBytesOverElapsedTime();
    void stalledSampleDoesNotRescaleTheGraph();
    void trimKeepsOneSamplePastTheLeftEdge();
    void timeLinesFallOnLocalWholeIntervals();
    void labelsDoNotOverlapAndStayOnTheirLines();
    void labelsNameTheDayOverSixHours();
    void rateUnitsFollowTheSize();
    void scrollIntervalIsOnePixel();
    void paintedTimeLinesMatchGridLines();
    void paintedTrafficSitsUnderItsTime();
};

#endif // BITCOIN_QT_TEST_TRAFFICGRAPHTESTS_H

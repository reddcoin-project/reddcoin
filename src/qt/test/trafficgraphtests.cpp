// Copyright (c) 2026 The Reddcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/test/trafficgraphtests.h>

#include <qt/trafficgraphwidget.h>

#include <QColor>
#include <QDate>
#include <QDateTime>
#include <QImage>
#include <QLocale>
#include <QTime>

#include <cmath>
#include <set>

using TrafficGraph::GridLine;

namespace {
constexpr int LEFT = 10;
constexpr int WIDTH = 900;

//! UTC time, as ms since the epoch.
qint64 Utc(int year, int month, int day, int hour, int minute, int second = 0, int msec = 0)
{
    return QDateTime(QDate(year, month, day), QTime(hour, minute, second, msec), Qt::UTC).toMSecsSinceEpoch();
}

//! 2 min 17.25 s past a 5 minute line, so the offset into the interval is not zero.
const qint64 NOW = Utc(2026, 12, 18, 5, 2, 17, 250);

//! Where a time belongs on the graph, without rounding.
double ExactX(qint64 time_ms, qint64 now_ms, int range_mins, int left = LEFT, int width = WIDTH)
{
    return left + width - double(width) * double(now_ms - time_ms) / (double(range_mins) * 60 * 1000);
}

std::set<int> Columns(const std::vector<GridLine>& lines)
{
    std::set<int> xs;
    for (const GridLine& line : lines) xs.insert(line.x);
    return xs;
}
} // namespace

void TrafficGraphTests::timeLinesSitAtTheirTime()
{
    // 30 minute range: lines every 5 minutes, newest at 05:00:00.
    const auto lines = TrafficGraph::GridLines(NOW, /*utc_offset_secs=*/0, 30, LEFT, WIDTH, /*label_width=*/30);
    QCOMPARE(int(lines.size()), 6);
    QCOMPARE(lines.front().time_ms, Utc(2026, 12, 18, 5, 0));
    for (size_t i = 0; i < lines.size(); ++i) {
        QCOMPARE(lines[i].time_ms, lines.front().time_ms - qint64(i) * 5 * 60 * 1000);
        QVERIFY(std::abs(lines[i].x - ExactX(lines[i].time_ms, NOW, 30)) <= 0.5);
    }
    // The 05:00 line is 137.25 s old: 68.6 px left of the right edge. The
    // old code subtracted that offset a second time and drew it at 773.
    QCOMPARE(lines.front().x, 841);
}

void TrafficGraphTests::timeLineAndSampleOfTheSameTimeShareAnX()
{
    for (const int range : {5, 30, 60, 180, 360, 1440}) {
        for (const GridLine& line : TrafficGraph::GridLines(NOW, 0, range, LEFT, WIDTH, 30)) {
            const float sample_x = TrafficGraph::TimeToX(line.time_ms, NOW, range, LEFT, WIDTH);
            QCOMPARE(line.x, int(std::lround(sample_x)));
        }
    }
}

void TrafficGraphTests::noTimeLineLeftOfTheGraph()
{
    for (const int range : {5, 30, 60, 180, 360, 1440}) {
        const qint64 interval_ms = TrafficGraph::GridIntervalSecs(range) * 1000;
        // Every offset into the interval, in tenths.
        for (int tenth = 0; tenth < 10; ++tenth) {
            const qint64 now = Utc(2026, 12, 18, 5, 0) + interval_ms * tenth / 10;
            const auto lines = TrafficGraph::GridLines(now, 0, range, LEFT, WIDTH, 30);
            QVERIFY(!lines.empty());
            int newer_x = LEFT + WIDTH + 1;
            for (const GridLine& line : lines) {
                QVERIFY(line.x >= LEFT);
                QVERIFY(line.x <= LEFT + WIDTH);
                // Newest first, right to left: an old line moved to the
                // right edge would break the order.
                QVERIFY(line.x < newer_x);
                newer_x = line.x;
            }
            // Nothing is missing: the next older line is off the left edge.
            QVERIFY(ExactX(lines.back().time_ms - interval_ms, now, range) < LEFT - 0.5 + 1e-9);
        }
    }
}

void TrafficGraphTests::timeLinesAndSamplesScrollTogether()
{
    const int range = 5;
    const qint64 later = NOW + 1000;
    // One second at 5 minutes over 900 px is 3 px.
    const double step = double(WIDTH) * 1000 / (range * 60 * 1000);
    const auto before = TrafficGraph::GridLines(NOW, 0, range, LEFT, WIDTH, 30);
    const auto after = TrafficGraph::GridLines(later, 0, range, LEFT, WIDTH, 30);
    int compared = 0;
    for (const GridLine& b : before) {
        for (const GridLine& a : after) {
            if (a.time_ms != b.time_ms) continue;
            const float sample_shift = TrafficGraph::TimeToX(b.time_ms, NOW, range, LEFT, WIDTH) -
                                       TrafficGraph::TimeToX(b.time_ms, later, range, LEFT, WIDTH);
            QVERIFY(std::abs(sample_shift - step) < 1e-3);
            QVERIFY(std::abs((b.x - a.x) - step) <= 1.0);
            ++compared;
        }
    }
    QCOMPARE(compared, 5);
}

void TrafficGraphTests::rateIsBytesOverElapsedTime()
{
    // 375 ms is one sample at the 5 minute range. Bytes per ms is kB/s.
    const float steady = TrafficGraph::Rate(50'000, 375);
    QVERIFY(std::abs(steady - 133.333f) < 0.01f);
    // A stalled GUI takes the next sample 10 s later. The same traffic over
    // the time that really passed is the same rate, not a spike. Dividing by
    // the nominal 375 ms, as the old code did, gave 3555 kB/s.
    const quint64 stalled_bytes = 50'000ULL * 10'000 / 375;
    QVERIFY(std::abs(TrafficGraph::Rate(stalled_bytes, 10'000) - steady) < 0.01f);
    QCOMPARE(TrafficGraph::Rate(1000, 0), 0.0f);
    QCOMPARE(TrafficGraph::Rate(0, 375), 0.0f);
}

void TrafficGraphTests::stalledSampleDoesNotRescaleTheGraph()
{
    TrafficGraphWidget widget;
    // 5 minutes: the sample timer's interval is 375 ms.
    widget.setGraphRangeMins(5);
    // Steady traffic of 133.3 kB/s, sampled on time.
    quint64 total = 0;
    qint64 now = NOW - 20'000;
    for (int i = 0; i < 10; ++i) {
        total += 50'000;
        now += 375;
        widget.recordTotals(total, total / 2, 375, now);
    }
    QVERIFY(std::abs(widget.fMax - 133.333f) < 0.01f);
    // The GUI stalls and the next sample comes 10 s later, at the same rate.
    // Dividing by the timer's 375 ms instead would make it 3555 kB/s.
    total += 50'000ULL * 10'000 / 375;
    now += 10'000;
    widget.recordTotals(total, total / 2, 10'000, now);
    QCOMPARE(widget.vSampleTimes.size(), 11);
    QVERIFY(std::abs(widget.vSamplesIn.front() - 133.333f) < 0.01f);
    QVERIFY(std::abs(widget.fMax - 133.333f) < 0.01f);
    // No time passed: no sample, and the bytes count towards the next one.
    widget.recordTotals(total + 1000, total, 0, now);
    QCOMPARE(widget.vSampleTimes.size(), 11);
}

void TrafficGraphTests::trimKeepsOneSamplePastTheLeftEdge()
{
    QQueue<float> in, out;
    QQueue<qint64> times;
    // A sample a minute for the last 10 minutes, newest first.
    for (int age = 0; age <= 10; ++age) {
        in.push_back(float(age));
        out.push_back(float(age) / 2);
        times.push_back(NOW - qint64(age) * 60 * 1000);
    }
    TrafficGraph::TrimSamples(in, out, times, NOW, /*range_mins=*/5);
    // 0 to 5 minutes old, and the 6 minute one past the edge.
    QCOMPARE(times.size(), 7);
    QCOMPARE(times.back(), NOW - 6 * 60 * 1000);
    QCOMPARE(in.size(), 7);
    QCOMPARE(out.size(), 7);
    // Off-screen traffic does not set the scale.
    in.push_back(1000.0f);
    out.push_back(0.0f);
    times.push_back(NOW - 30 * 60 * 1000);
    TrafficGraph::TrimSamples(in, out, times, NOW, 5);
    QCOMPARE(TrafficGraph::MaxRate(in, out), 6.0f);

    // At most MAX_SAMPLES + 1, even when all are on screen.
    in.clear(), out.clear(), times.clear();
    for (int i = 0; i < 2 * TrafficGraph::MAX_SAMPLES; ++i) {
        in.push_back(1), out.push_back(1), times.push_back(NOW - i);
    }
    TrafficGraph::TrimSamples(in, out, times, NOW, 5);
    QCOMPARE(times.size(), TrafficGraph::MAX_SAMPLES + 1);
    QCOMPARE(TrafficGraph::MaxRate({}, {}), 0.0f);
}

void TrafficGraphTests::timeLinesFallOnLocalWholeIntervals()
{
    // India (+5:30) and Newfoundland (-3:30): hourly lines at 24 hours fall
    // on local whole hours, which are half past in UTC.
    for (const qint64 offset : {qint64{5 * 3600 + 1800}, qint64{-(3 * 3600 + 1800)}}) {
        const auto lines = TrafficGraph::GridLines(NOW, offset, 1440, LEFT, WIDTH, 30);
        QVERIFY(!lines.empty());
        for (const GridLine& line : lines) {
            QCOMPARE((line.time_ms / 1000 + offset) % 3600, qint64{0});
            QCOMPARE((line.time_ms / 1000) % 3600, qint64{1800});
            QVERIFY(TrafficGraph::Label(line.time_ms, offset, 1440).endsWith(QStringLiteral(":00")));
        }
    }
}

void TrafficGraphTests::labelsDoNotOverlapAndStayOnTheirLines()
{
    // Wide enough: every line is labelled.
    for (const GridLine& line : TrafficGraph::GridLines(NOW, 0, 30, LEFT, WIDTH, 40)) {
        QVERIFY(line.labelled);
    }

    // 24 hours in 700 px: 29 px between lines, labels 60 px wide.
    const int width = 700, label_width = 60;
    const auto before = TrafficGraph::GridLines(NOW, 0, 1440, LEFT, width, label_width);
    // 37 minutes later the same lines carry the labels.
    const auto after = TrafficGraph::GridLines(NOW + 37 * 60 * 1000, 0, 1440, LEFT, width, label_width);
    for (const auto* lines : {&before, &after}) {
        int last_x = -1000, labelled = 0;
        for (const GridLine& line : *lines) {
            if (!line.labelled) continue;
            QVERIFY(std::abs(last_x - line.x) >= label_width + 10);
            last_x = line.x;
            ++labelled;
        }
        QVERIFY(labelled >= 6);
        QVERIFY(labelled < int(lines->size()));
    }
    int compared = 0;
    for (const GridLine& b : before) {
        for (const GridLine& a : after) {
            if (a.time_ms != b.time_ms) continue;
            QCOMPARE(a.labelled, b.labelled);
            ++compared;
        }
    }
    QVERIFY(compared >= 20);
}

void TrafficGraphTests::labelsNameTheDayOverSixHours()
{
    // Midnight of Friday 18 December 2026 in Sydney (+11:00).
    const qint64 sydney = 11 * 3600;
    const qint64 midnight = Utc(2026, 12, 17, 13, 0);
    // No default locale is set, so this is the system locale that
    // QDateTime::toString uses.
    const QLocale locale;
    QCOMPARE(TrafficGraph::Label(midnight, sydney, 360), QStringLiteral("00:00"));
    QCOMPARE(TrafficGraph::Label(midnight, sydney, 361), QString(locale.dayName(5, QLocale::ShortFormat) + QStringLiteral(" 00:00")));
    QCOMPARE(TrafficGraph::Label(midnight - 3600 * 1000, sydney, 1440), QString(locale.dayName(4, QLocale::ShortFormat) + QStringLiteral(" 23:00")));
    QCOMPARE(TrafficGraph::Label(midnight, 0, 30), QStringLiteral("13:00"));
}

void TrafficGraphTests::rateUnitsFollowTheSize()
{
    QCOMPARE(TrafficGraph::FormatRate(0.1f), QStringLiteral("100 B/s"));
    QCOMPARE(TrafficGraph::FormatRate(0.5f), QStringLiteral("500 B/s"));
    QCOMPARE(TrafficGraph::FormatRate(1.0f), QStringLiteral("1 kB/s"));
    QCOMPARE(TrafficGraph::FormatRate(100.0f), QStringLiteral("100 kB/s"));
    QCOMPARE(TrafficGraph::FormatRate(1000.0f), QStringLiteral("1 MB/s"));
    QCOMPARE(TrafficGraph::FormatRate(10000.0f), QStringLiteral("10 MB/s"));
}

void TrafficGraphTests::scrollIntervalIsOnePixel()
{
    QCOMPARE(TrafficGraph::ScrollIntervalMs(5, 1400), 214);
    QCOMPARE(TrafficGraph::ScrollIntervalMs(1440, 1400), 61714);
    // Never more than 20 repaints a second.
    QCOMPARE(TrafficGraph::ScrollIntervalMs(5, 10000), 50);
    // No division by zero before the widget is laid out or the range is set.
    QVERIFY(TrafficGraph::ScrollIntervalMs(30, 0) > 0);
    QVERIFY(TrafficGraph::ScrollIntervalMs(0, 800) > 0);
}

namespace {
constexpr int GRAPH_WIDTH = 820, GRAPH_HEIGHT = 300, MARGIN = 10;

bool IsGrid(QRgb c) { return QColor(c) == QColor(Qt::gray); }
bool IsTraffic(QRgb c) { return qGreen(c) > 100 && qRed(c) < 100 && qBlue(c) < 100; }
} // namespace

void TrafficGraphTests::paintedTimeLinesMatchGridLines()
{
    for (const int range : {5, 30, 1440}) {
        TrafficGraphWidget widget;
        widget.resize(GRAPH_WIDTH, GRAPH_HEIGHT);
        widget.nMins = range;
        widget.clock = [] { return NOW; };
        const QImage image = widget.grab().toImage();
        QCOMPARE(image.width(), GRAPH_WIDTH);

        const qint64 offset = QDateTime::fromMSecsSinceEpoch(NOW).offsetFromUtc();
        const auto expected = Columns(TrafficGraph::GridLines(NOW, offset, range, MARGIN, GRAPH_WIDTH - 2 * MARGIN, 30));
        // A row near the top: no labels, and with no traffic no rate lines.
        std::set<int> painted;
        for (int x = 0; x < image.width(); ++x) {
            if (IsGrid(image.pixel(x, MARGIN + 5))) painted.insert(x);
        }
        QCOMPARE(painted, expected);
    }
}

void TrafficGraphTests::paintedTrafficSitsUnderItsTime()
{
    const int range = 5;
    const int plot_width = GRAPH_WIDTH - 2 * MARGIN;
    const qint64 offset = QDateTime::fromMSecsSinceEpoch(NOW).offsetFromUtc();
    const auto lines = TrafficGraph::GridLines(NOW, offset, range, MARGIN, plot_width, 30);
    QVERIFY(lines.size() >= 3);
    const GridLine target = lines[1];

    TrafficGraphWidget widget;
    widget.resize(GRAPH_WIDTH, GRAPH_HEIGHT);
    widget.nMins = range;
    widget.clock = [] { return NOW; };
    // A sample every 375 ms, oldest first: 1 kB/s, and 10 kB/s within 10 s
    // of the target line's time. A stalled GUI took no samples for 30 s
    // after the burst, so placing samples by their count instead of their
    // time would draw the burst 80 px right of its line.
    for (qint64 t = NOW - range * 60 * 1000; t <= NOW; t += 375) {
        if (t > target.time_ms + 20'000 && t < target.time_ms + 50'000) continue;
        const float rate = std::abs(t - target.time_ms) <= 10'000 ? 10.0f : 1.0f;
        widget.addSample(rate, 0.0f, t);
    }
    QCOMPARE(widget.fMax, 10.0f);
    const QImage image = widget.grab().toImage();

    // Near the top only the 10 kB/s burst reaches; it is 20 s wide, 53 px.
    const int row = MARGIN + 5;
    int first = -1, last = -1;
    for (int x = 0; x < image.width(); ++x) {
        if (!IsTraffic(image.pixel(x, row))) continue;
        if (first < 0) first = x;
        last = x;
    }
    QVERIFY(first >= 0);
    const double burst = 20'000.0 * plot_width / (range * 60 * 1000);
    QVERIFY(std::abs((last - first) - burst) <= 4);
    // The burst is centred on the line drawn for its time.
    QVERIFY(std::abs((first + last) / 2.0 - target.x) <= 1.5);
    QVERIFY(IsGrid(image.pixel(target.x, row)));
}

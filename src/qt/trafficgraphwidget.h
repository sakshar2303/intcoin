// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_TRAFFICGRAPHWIDGET_H
#define INTCOIN_QT_TRAFFICGRAPHWIDGET_H

#include <QWidget>
#include <QQueue>

class QPaintEvent;
class QTimer;

namespace gui {

/**
 * Traffic graph widget that shows network bandwidth usage.
 * Displays sent/received bytes per second over time.
 */
class TrafficGraphWidget : public QWidget
{
    Q_OBJECT

public:
    explicit TrafficGraphWidget(QWidget* parent = nullptr);
    ~TrafficGraphWidget() override;

    //! Set graph time range in minutes
    void SetGraphRangeMins(int minutes);

    //! Get current range in minutes
    int GetGraphRangeMins() const { return m_rangeMins; }

    //! Clear all samples
    void Clear();

public Q_SLOTS:
    //! Update traffic totals (bytes)
    void UpdateRates(quint64 totalBytesIn, quint64 totalBytesOut);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void PaintPath(QPainterPath& path, const QQueue<float>& samples);

    QTimer* m_timer;
    int m_rangeMins;

    // Samples per minute depends on update frequency
    static constexpr int DESIRED_SAMPLES = 800;

    // Traffic samples (bytes per second)
    QQueue<float> m_samplesIn;
    QQueue<float> m_samplesOut;

    // Previous totals for rate calculation
    quint64 m_lastBytesIn;
    quint64 m_lastBytesOut;

    // Peak values for scaling
    float m_peakIn;
    float m_peakOut;
};

} // namespace gui

#endif // INTCOIN_QT_TRAFFICGRAPHWIDGET_H

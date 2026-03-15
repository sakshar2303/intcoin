// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <qt/trafficgraphwidget.h>
#include <qt/guiconstants.h>

#include <QPainter>
#include <QPainterPath>
#include <QTimer>

namespace gui {

// Update interval in milliseconds
static constexpr int UPDATE_INTERVAL_MS = 1000;

TrafficGraphWidget::TrafficGraphWidget(QWidget* parent)
    : QWidget(parent)
    , m_timer(nullptr)
    , m_rangeMins(10)
    , m_lastBytesIn(0)
    , m_lastBytesOut(0)
    , m_peakIn(1.0f)
    , m_peakOut(1.0f)
{
    setMinimumSize(200, 150);

    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, QOverload<>::of(&TrafficGraphWidget::update));
    m_timer->start(UPDATE_INTERVAL_MS);
}

TrafficGraphWidget::~TrafficGraphWidget() = default;

void TrafficGraphWidget::SetGraphRangeMins(int minutes)
{
    m_rangeMins = minutes;

    // Recalculate max samples based on new range
    int maxSamples = (m_rangeMins * 60 * 1000) / UPDATE_INTERVAL_MS;

    // Trim samples if needed
    while (m_samplesIn.size() > maxSamples) {
        m_samplesIn.dequeue();
    }
    while (m_samplesOut.size() > maxSamples) {
        m_samplesOut.dequeue();
    }

    update();
}

void TrafficGraphWidget::Clear()
{
    m_samplesIn.clear();
    m_samplesOut.clear();
    m_lastBytesIn = 0;
    m_lastBytesOut = 0;
    m_peakIn = 1.0f;
    m_peakOut = 1.0f;
    update();
}

void TrafficGraphWidget::UpdateRates(quint64 totalBytesIn, quint64 totalBytesOut)
{
    // Calculate bytes per second
    float rateIn = 0.0f;
    float rateOut = 0.0f;

    if (m_lastBytesIn > 0 && totalBytesIn >= m_lastBytesIn) {
        rateIn = static_cast<float>(totalBytesIn - m_lastBytesIn);
    }
    if (m_lastBytesOut > 0 && totalBytesOut >= m_lastBytesOut) {
        rateOut = static_cast<float>(totalBytesOut - m_lastBytesOut);
    }

    m_lastBytesIn = totalBytesIn;
    m_lastBytesOut = totalBytesOut;

    // Add samples
    m_samplesIn.enqueue(rateIn);
    m_samplesOut.enqueue(rateOut);

    // Update peaks
    if (rateIn > m_peakIn) m_peakIn = rateIn;
    if (rateOut > m_peakOut) m_peakOut = rateOut;

    // Calculate max samples based on range
    int maxSamples = (m_rangeMins * 60 * 1000) / UPDATE_INTERVAL_MS;

    // Trim old samples
    while (m_samplesIn.size() > maxSamples) {
        m_samplesIn.dequeue();
    }
    while (m_samplesOut.size() > maxSamples) {
        m_samplesOut.dequeue();
    }

    // Decay peaks over time
    m_peakIn *= 0.999f;
    m_peakOut *= 0.999f;

    // Ensure minimum peak
    if (m_peakIn < 1024.0f) m_peakIn = 1024.0f;  // 1 KB/s minimum
    if (m_peakOut < 1024.0f) m_peakOut = 1024.0f;
}

void TrafficGraphWidget::PaintPath(QPainterPath& path, const QQueue<float>& samples)
{
    if (samples.isEmpty()) {
        return;
    }

    int h = height();
    int w = width();
    float peak = qMax(m_peakIn, m_peakOut);

    // Start from bottom-right
    path.moveTo(w, h);

    // Draw samples right-to-left (newest first)
    int numSamples = samples.size();
    for (int i = 0; i < numSamples; ++i) {
        float sample = samples.at(numSamples - 1 - i);
        float x = w - (static_cast<float>(i) / qMax(numSamples - 1, 1)) * w;
        float y = h - (sample / peak) * (h - 10);

        if (i == 0) {
            path.lineTo(x, y);
        } else {
            path.lineTo(x, y);
        }
    }

    // Close path to bottom-left
    path.lineTo(0, h);
}

void TrafficGraphWidget::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    // Background
    painter.fillRect(rect(), QColor(colors::BG_DARK));

    // Draw grid lines
    painter.setPen(QPen(QColor(60, 60, 60), 1, Qt::DotLine));
    int h = height();
    int w = width();

    // Horizontal grid lines (4 divisions)
    for (int i = 1; i < 4; ++i) {
        int y = (h * i) / 4;
        painter.drawLine(0, y, w, y);
    }

    // Vertical grid lines (based on time range)
    int vLines = qMin(m_rangeMins, 10);
    for (int i = 1; i < vLines; ++i) {
        int x = (w * i) / vLines;
        painter.drawLine(x, 0, x, h);
    }

    // Draw traffic paths
    if (!m_samplesIn.isEmpty()) {
        // Incoming traffic (cyan, filled)
        QPainterPath pathIn;
        PaintPath(pathIn, m_samplesIn);

        QColor inColor(colors::CYAN);
        inColor.setAlpha(80);
        painter.fillPath(pathIn, inColor);

        painter.setPen(QPen(QColor(colors::CYAN), 2));
        painter.drawPath(pathIn);
    }

    if (!m_samplesOut.isEmpty()) {
        // Outgoing traffic (purple, filled)
        QPainterPath pathOut;
        PaintPath(pathOut, m_samplesOut);

        QColor outColor(colors::PURPLE);
        outColor.setAlpha(80);
        painter.fillPath(pathOut, outColor);

        painter.setPen(QPen(QColor(colors::PURPLE), 2));
        painter.drawPath(pathOut);
    }

    // Draw legend
    painter.setFont(QFont("Sans", 9));

    // Peak rate label
    float peak = qMax(m_peakIn, m_peakOut);
    QString peakLabel;
    if (peak >= 1048576) {
        peakLabel = QString("%1 MB/s").arg(peak / 1048576.0, 0, 'f', 1);
    } else if (peak >= 1024) {
        peakLabel = QString("%1 KB/s").arg(peak / 1024.0, 0, 'f', 1);
    } else {
        peakLabel = QString("%1 B/s").arg(peak, 0, 'f', 0);
    }

    painter.setPen(QColor(150, 150, 150));
    painter.drawText(5, 15, peakLabel);

    // Legend
    int legendY = h - 20;

    // In
    painter.setPen(QColor(colors::CYAN));
    painter.drawText(5, legendY, tr("In:"));

    if (!m_samplesIn.isEmpty()) {
        float lastIn = m_samplesIn.last();
        QString inLabel;
        if (lastIn >= 1048576) {
            inLabel = QString("%1 MB/s").arg(lastIn / 1048576.0, 0, 'f', 1);
        } else if (lastIn >= 1024) {
            inLabel = QString("%1 KB/s").arg(lastIn / 1024.0, 0, 'f', 1);
        } else {
            inLabel = QString("%1 B/s").arg(lastIn, 0, 'f', 0);
        }
        painter.drawText(25, legendY, inLabel);
    }

    // Out
    painter.setPen(QColor(colors::PURPLE));
    painter.drawText(w / 2, legendY, tr("Out:"));

    if (!m_samplesOut.isEmpty()) {
        float lastOut = m_samplesOut.last();
        QString outLabel;
        if (lastOut >= 1048576) {
            outLabel = QString("%1 MB/s").arg(lastOut / 1048576.0, 0, 'f', 1);
        } else if (lastOut >= 1024) {
            outLabel = QString("%1 KB/s").arg(lastOut / 1024.0, 0, 'f', 1);
        } else {
            outLabel = QString("%1 B/s").arg(lastOut, 0, 'f', 0);
        }
        painter.drawText(w / 2 + 30, legendY, outLabel);
    }
}

} // namespace gui

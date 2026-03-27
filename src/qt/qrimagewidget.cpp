// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/qrimagewidget.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDrag>
#include <QFileDialog>
#include <QImageWriter>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>

#ifdef USE_QRCODE
#include <qrencode.h>
#endif

namespace gui {

// QR code size constants
static constexpr int QR_IMAGE_SIZE = 300;     // Pixels for export
[[maybe_unused]] static constexpr int QR_MARGIN = 4;           // Quiet zone modules (for future use)
[[maybe_unused]] static constexpr int QR_MODULE_SIZE = 4;      // Pixels per module for display (for future use)

QRImageWidget::QRImageWidget(QWidget* parent)
    : QLabel(parent)
    , m_contextMenu(nullptr)
{
    // Setup context menu
    m_contextMenu = new QMenu(this);
    m_contextMenu->addAction(tr("Save QR Code"), this, &QRImageWidget::SaveImage);
    m_contextMenu->addAction(tr("Copy QR Code"), this, &QRImageWidget::CopyImage);

    // Set default appearance
    setAlignment(Qt::AlignCenter);
    setMinimumSize(200, 200);
    setStyleSheet(QString("QLabel { background-color: white; border: 1px solid %1; border-radius: 8px; }").arg(colors::PURPLE));

    Clear();
}

QRImageWidget::~QRImageWidget() = default;

bool QRImageWidget::SetQRData(const QString& data)
{
    if (data.isEmpty()) {
        Clear();
        return false;
    }

    if (data.length() > MAX_URI_LENGTH) {
        Clear();
        setText(tr("Data too long for QR code\n(max %1 characters)").arg(MAX_URI_LENGTH));
        return false;
    }

    m_data = data;

    if (!GenerateQRCode(data)) {
        Clear();
        setText(tr("Could not generate QR code"));
        return false;
    }

    return true;
}

void QRImageWidget::Clear()
{
    m_image = QImage();
    m_data.clear();
    setText(tr("QR Code"));
    setPixmap(QPixmap());
}

bool QRImageWidget::GenerateQRCode(const QString& data)
{
#ifdef USE_QRCODE
    // Generate QR code using libqrencode
    QRcode* code = QRcode_encodeString(data.toUtf8().constData(),
                                        0, // Auto-select version
                                        QR_ECLEVEL_L, // Low error correction
                                        QR_MODE_8, // 8-bit mode
                                        1); // Case-sensitive

    if (!code) {
        return false;
    }

    // Calculate image size
    int moduleCount = code->width;
    int totalSize = (moduleCount + QR_MARGIN * 2) * QR_MODULE_SIZE;

    // Create image
    m_image = QImage(totalSize, totalSize, QImage::Format_RGB32);
    m_image.fill(Qt::white);

    QPainter painter(&m_image);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);

    // Draw modules
    for (int y = 0; y < moduleCount; ++y) {
        for (int x = 0; x < moduleCount; ++x) {
            if (code->data[y * moduleCount + x] & 1) {
                painter.drawRect((x + QR_MARGIN) * QR_MODULE_SIZE,
                                (y + QR_MARGIN) * QR_MODULE_SIZE,
                                QR_MODULE_SIZE, QR_MODULE_SIZE);
            }
        }
    }

    painter.end();
    QRcode_free(code);

    // Scale and display
    QPixmap pixmap = QPixmap::fromImage(m_image);
    setPixmap(pixmap.scaled(size(), Qt::KeepAspectRatio, Qt::FastTransformation));

    return true;
#else
    // Fallback: Generate a simple placeholder when libqrencode is not available
    // In production, libqrencode should always be available

    // Create a simple placeholder image
    int size = 200;
    m_image = QImage(size, size, QImage::Format_RGB32);
    m_image.fill(Qt::white);

    QPainter painter(&m_image);
    painter.setPen(QPen(QColor(colors::PURPLE), 2));
    painter.setBrush(Qt::NoBrush);

    // Draw border
    painter.drawRect(10, 10, size - 20, size - 20);

    // Draw QR-like pattern (decorative)
    painter.setBrush(Qt::black);
    // Corner squares
    painter.drawRect(20, 20, 40, 40);
    painter.drawRect(size - 60, 20, 40, 40);
    painter.drawRect(20, size - 60, 40, 40);

    // Inner squares
    painter.setBrush(Qt::white);
    painter.drawRect(28, 28, 24, 24);
    painter.drawRect(size - 52, 28, 24, 24);
    painter.drawRect(28, size - 52, 24, 24);

    painter.setBrush(Qt::black);
    painter.drawRect(34, 34, 12, 12);
    painter.drawRect(size - 46, 34, 12, 12);
    painter.drawRect(34, size - 46, 12, 12);

    // Text
    painter.setPen(Qt::black);
    QFont font = painter.font();
    font.setPixelSize(10);
    painter.setFont(font);
    painter.drawText(QRect(0, size / 2 - 10, size, 20), Qt::AlignCenter, "QR Code");
    painter.drawText(QRect(0, size / 2 + 5, size, 20), Qt::AlignCenter, "(libqrencode required)");

    painter.end();

    QPixmap pixmap = QPixmap::fromImage(m_image);
    setPixmap(pixmap.scaled(this->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));

    return true;
#endif
}

bool QRImageWidget::SaveImage()
{
    if (m_image.isNull()) {
        return false;
    }

    QString filename = QFileDialog::getSaveFileName(this,
        tr("Save QR Code"),
        QString(),
        tr("PNG Image (*.png);;JPEG Image (*.jpg);;All Files (*)"));

    if (filename.isEmpty()) {
        return false;  // User cancelled
    }

    // Ensure file has extension
    if (!filename.endsWith(".png", Qt::CaseInsensitive) &&
        !filename.endsWith(".jpg", Qt::CaseInsensitive) &&
        !filename.endsWith(".jpeg", Qt::CaseInsensitive)) {
        filename += ".png";
    }

    // Scale to export size
    QImage exportImage = m_image.scaled(QR_IMAGE_SIZE, QR_IMAGE_SIZE,
                                         Qt::KeepAspectRatio, Qt::SmoothTransformation);

    if (!exportImage.save(filename)) {
        ShowWarning(this, tr("Save Error"),
                    tr("Could not save QR code to file '%1'.").arg(filename));
        return false;
    }

    ShowInfo(this, tr("Saved"),
             tr("QR code saved to '%1'.").arg(filename));
    return true;
}

void QRImageWidget::CopyImage()
{
    if (m_image.isNull()) {
        return;
    }

    // Scale to export size
    QImage exportImage = m_image.scaled(QR_IMAGE_SIZE, QR_IMAGE_SIZE,
                                         Qt::KeepAspectRatio, Qt::SmoothTransformation);

    QApplication::clipboard()->setImage(exportImage);
}

void QRImageWidget::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && HasImage()) {
        // Start drag for image
        QMimeData* mimeData = new QMimeData();
        mimeData->setImageData(m_image);
        mimeData->setText(m_data);

        QDrag* drag = new QDrag(this);
        drag->setMimeData(mimeData);
        drag->setPixmap(QPixmap::fromImage(m_image.scaled(64, 64, Qt::KeepAspectRatio)));
        drag->exec(Qt::CopyAction);
    }

    QLabel::mousePressEvent(event);
}

void QRImageWidget::contextMenuEvent(QContextMenuEvent* event)
{
    if (HasImage()) {
        m_contextMenu->exec(event->globalPos());
    }
}

} // namespace gui

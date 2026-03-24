// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_QRIMAGEWIDGET_H
#define INTCOIN_QT_QRIMAGEWIDGET_H

#include <QImage>
#include <QLabel>

class QMenu;

namespace gui {

// Maximum URI length for QR code generation
static constexpr int MAX_URI_LENGTH = 255;

/**
 * Widget for displaying QR codes.
 * Supports saving to file and copying to clipboard.
 */
class QRImageWidget : public QLabel
{
    Q_OBJECT

public:
    explicit QRImageWidget(QWidget* parent = nullptr);
    ~QRImageWidget() override;

    //! Set the data to encode as QR code (returns false on error)
    bool SetQRData(const QString& data);

    //! Clear the QR code
    void Clear();

    //! Check if a valid QR code is displayed
    bool HasImage() const { return !m_image.isNull(); }

    //! Get the QR code image
    QImage GetImage() const { return m_image; }

    //! Get the currently encoded data
    QString GetData() const { return m_data; }

public Q_SLOTS:
    //! Save the QR code to a file (returns true on success, false on cancel/error)
    bool SaveImage();

    //! Copy the QR code to clipboard
    void CopyImage();

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    //! Generate QR code image from data
    bool GenerateQRCode(const QString& data);

    QImage m_image;
    QString m_data;
    QMenu* m_contextMenu;
};

} // namespace gui

#endif // INTCOIN_QT_QRIMAGEWIDGET_H

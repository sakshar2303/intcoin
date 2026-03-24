// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_QRCODEDIALOG_H
#define INTCOIN_QT_QRCODEDIALOG_H

#include <QDialog>

namespace gui {
class QRImageWidget;
}

QT_BEGIN_NAMESPACE
class QLabel;
class QLineEdit;
class QPushButton;
QT_END_NAMESPACE

/**
 * Dialog for displaying QR codes.
 *
 * Shows a QR code for an INTcoin payment URI with options to:
 * - Copy the URI to clipboard
 * - Save the QR code image
 * - Copy the QR code image
 */
class QRCodeDialog : public QDialog
{
    Q_OBJECT

public:
    explicit QRCodeDialog(QWidget* parent = nullptr);
    ~QRCodeDialog();

    /**
     * Set the address and optional payment details.
     *
     * @param address INTcoin address
     * @param label Optional label
     * @param amount Optional amount (in base units)
     * @param message Optional message
     */
    void setInfo(const QString& address, const QString& label = QString(),
                 int64_t amount = 0, const QString& message = QString());

    /**
     * Set the data directly (URI or plain address).
     */
    void setData(const QString& data);

private Q_SLOTS:
    void copyURI();
    void saveImage();

private:
    gui::QRImageWidget* m_qrWidget{nullptr};
    QLabel* m_labelAddress{nullptr};
    QLineEdit* m_editURI{nullptr};
    QPushButton* m_copyButton{nullptr};
    QPushButton* m_saveButton{nullptr};
    QPushButton* m_closeButton{nullptr};

    QString m_uri;

    void createUI();
    QString buildURI(const QString& address, const QString& label,
                     int64_t amount, const QString& message);
};

#endif // INTCOIN_QT_QRCODEDIALOG_H

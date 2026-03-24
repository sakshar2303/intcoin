// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_OPENURIDIALOG_H
#define INTCOIN_QT_OPENURIDIALOG_H

#include <QDialog>
#include <QString>

class QLabel;
class QLineEdit;
class QPushButton;
class QTextEdit;

namespace gui {

/**
 * Dialog for pasting and parsing INTcoin URIs (IIP-21).
 *
 * Allows users to paste a intcoin: URI to initiate a payment.
 */
class OpenURIDialog : public QDialog
{
    Q_OBJECT

public:
    explicit OpenURIDialog(QWidget* parent = nullptr);
    ~OpenURIDialog() override = default;

    /**
     * Get the entered URI.
     */
    QString getURI() const;

    /**
     * Set example URI text.
     */
    void setExampleURI(const QString& example);

public Q_SLOTS:
    void accept() override;

private Q_SLOTS:
    void OnPasteClicked();
    void OnClearClicked();
    void OnURIChanged();

private:
    void SetupUI();
    bool ValidateURI(const QString& uri, QString& error);

    // UI elements
    QLabel* m_titleLabel{nullptr};
    QLabel* m_descriptionLabel{nullptr};
    QLabel* m_uriLabel{nullptr};
    QLineEdit* m_uriEdit{nullptr};
    QPushButton* m_pasteButton{nullptr};
    QPushButton* m_clearButton{nullptr};
    QLabel* m_exampleLabel{nullptr};
    QLabel* m_statusLabel{nullptr};
    QPushButton* m_okButton{nullptr};
    QPushButton* m_cancelButton{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_OPENURIDIALOG_H

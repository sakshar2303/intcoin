// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_DIALOGS_EDITADDRESSDIALOG_H
#define INTCOIN_QT_DIALOGS_EDITADDRESSDIALOG_H

#include <QDialog>

class QLineEdit;
class QComboBox;
class QLabel;
class QPushButton;

namespace gui {

class INodeInterface;

/**
 * Dialog for adding or editing an address book entry.
 */
class EditAddressDialog : public QDialog {
    Q_OBJECT

public:
    enum class Mode {
        NewReceiving,  // Generate new receiving address
        NewSending,    // Add new sending (contact) address
        Edit           // Edit existing label
    };

    explicit EditAddressDialog(Mode mode, INodeInterface* nodeInterface, QWidget* parent = nullptr);
    ~EditAddressDialog() override = default;

    // Set existing address/label for editing
    void setData(const QString& address, const QString& label);

    // Get result
    QString address() const;
    QString label() const;

public Q_SLOTS:
    void accept() override;

private Q_SLOTS:
    void onAddressChanged();

private:
    void setupUI();
    bool validateAddress(const QString& address);

    Mode m_mode;
    INodeInterface* m_nodeInterface{nullptr};

    QLabel* m_titleLabel{nullptr};
    QLabel* m_addressLabel{nullptr};
    QLineEdit* m_addressEdit{nullptr};
    QLabel* m_labelLabel{nullptr};
    QLineEdit* m_labelEdit{nullptr};
    QLabel* m_errorLabel{nullptr};
    QPushButton* m_okButton{nullptr};
    QPushButton* m_cancelButton{nullptr};
};

} // namespace gui

#endif // INTCOIN_QT_DIALOGS_EDITADDRESSDIALOG_H

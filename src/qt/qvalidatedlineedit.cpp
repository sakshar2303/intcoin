// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/qvalidatedlineedit.h>
#include <qt/guiconstants.h>

#include <QValidator>

QValidatedLineEdit::QValidatedLineEdit(QWidget* parent)
    : QLineEdit(parent)
{
    connect(this, &QValidatedLineEdit::textChanged, this, &QValidatedLineEdit::markValid);
}

void QValidatedLineEdit::setText(const QString& text)
{
    QLineEdit::setText(text);
    checkValidity();
}

void QValidatedLineEdit::setValid(bool valid)
{
    if (valid == m_valid) {
        return;
    }

    if (valid) {
        setStyleSheet("");
    } else {
        // Use INTcoin color scheme for invalid state
        setStyleSheet(QString("QValidatedLineEdit { border: 2px solid %1; background-color: %2; }")
                      .arg(gui::colors::COLOR_ERROR)
                      .arg(gui::colors::ERROR_BG));
    }
    m_valid = valid;
}

void QValidatedLineEdit::focusInEvent(QFocusEvent* evt)
{
    // Clear invalid flag on focus
    setValid(true);

    QLineEdit::focusInEvent(evt);
}

void QValidatedLineEdit::focusOutEvent(QFocusEvent* evt)
{
    checkValidity();

    QLineEdit::focusOutEvent(evt);
}

void QValidatedLineEdit::markValid()
{
    // As long as a user is typing ensure we display state as valid
    setValid(true);
}

void QValidatedLineEdit::clear()
{
    setValid(true);
    QLineEdit::clear();
}

void QValidatedLineEdit::setEnabled(bool enabled)
{
    if (!enabled) {
        // A disabled QValidatedLineEdit should be marked valid
        setValid(true);
    } else {
        // Recheck validity when QValidatedLineEdit gets enabled
        checkValidity();
    }

    QLineEdit::setEnabled(enabled);
}

void QValidatedLineEdit::checkValidity()
{
    if (text().isEmpty()) {
        setValid(true);
    } else if (hasAcceptableInput()) {
        setValid(true);

        // Check contents on focus out
        if (m_checkValidator) {
            QString address = text();
            int pos = 0;
            if (m_checkValidator->validate(address, pos) == QValidator::Acceptable) {
                setValid(true);
            } else {
                setValid(false);
            }
        }
    } else {
        setValid(false);
    }

    Q_EMIT validationDidChange(this);
}

void QValidatedLineEdit::setCheckValidator(const QValidator* v)
{
    m_checkValidator = v;
    checkValidity();
}

bool QValidatedLineEdit::isValid()
{
    // Use checkValidator in case the QValidatedLineEdit is disabled
    if (m_checkValidator) {
        QString address = text();
        int pos = 0;
        if (m_checkValidator->validate(address, pos) == QValidator::Acceptable) {
            return true;
        }
    }

    return m_valid;
}

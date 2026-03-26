// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_QVALIDATEDLINEEDIT_H
#define INTCOIN_QT_QVALIDATEDLINEEDIT_H

#include <QLineEdit>

/**
 * Line edit that can be marked as "invalid" to show input validation feedback.
 *
 * When marked as invalid, it will display a red border/background until the user
 * focuses the field or starts typing. This provides visual feedback for form
 * validation without blocking user input.
 *
 * Two validation modes are supported:
 * - Manual: Call setValid(bool) to control validity state
 * - Automatic: Set a QValidator via setCheckValidator() for automatic validation
 *
 * The widget clears its invalid state when focused, allowing the user to correct
 * input without persistent error styling.
 */
class QValidatedLineEdit : public QLineEdit
{
    Q_OBJECT

public:
    explicit QValidatedLineEdit(QWidget* parent = nullptr);

    /**
     * Clear the input and reset to valid state.
     */
    void clear();

    /**
     * Set a validator for automatic validation checks.
     *
     * This is separate from QLineEdit::setValidator() and is used specifically
     * for validation feedback on focus out. The validator is not enforced during
     * typing, only checked when the field loses focus.
     *
     * @param v Validator to use (ownership not transferred)
     */
    void setCheckValidator(const QValidator* v);

    /**
     * Check if the current input is valid.
     *
     * Uses the check validator if set, otherwise returns the manual valid state.
     */
    bool isValid();

protected:
    void focusInEvent(QFocusEvent* evt) override;
    void focusOutEvent(QFocusEvent* evt) override;

private:
    bool m_valid{true};
    const QValidator* m_checkValidator{nullptr};

public Q_SLOTS:
    /**
     * Set the text and check validity.
     */
    void setText(const QString& text);

    /**
     * Manually set the validation state.
     *
     * @param valid true for valid (normal style), false for invalid (error style)
     */
    void setValid(bool valid);

    /**
     * Override setEnabled to handle validation state correctly.
     */
    void setEnabled(bool enabled);

Q_SIGNALS:
    /**
     * Emitted when the validation state changes.
     *
     * @param validatedLineEdit Pointer to this widget
     */
    void validationDidChange(QValidatedLineEdit* validatedLineEdit);

private Q_SLOTS:
    /**
     * Mark as valid while user is typing.
     */
    void markValid();

    /**
     * Check validity against validator.
     */
    void checkValidity();
};

#endif // INTCOIN_QT_QVALIDATEDLINEEDIT_H

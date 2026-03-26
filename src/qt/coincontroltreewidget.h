// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_COINCONTROLTREEWIDGET_H
#define INTCOIN_QT_COINCONTROLTREEWIDGET_H

#include <QKeyEvent>
#include <QTreeWidget>

/**
 * Custom tree widget for coin control with keyboard shortcuts.
 *
 * Provides the following keyboard shortcuts:
 * - Space: Toggle checkbox selection for current item
 * - Escape: Accept and close the dialog
 * - Arrow keys: Navigate between items (handled by base class)
 * - Ctrl+C: Copy selected item data to clipboard
 */
class CoinControlTreeWidget : public QTreeWidget
{
    Q_OBJECT

public:
    explicit CoinControlTreeWidget(QWidget *parent = nullptr);

protected:
    /**
     * Handle key press events for custom shortcuts.
     */
    void keyPressEvent(QKeyEvent *event) override;
};

#endif // INTCOIN_QT_COINCONTROLTREEWIDGET_H

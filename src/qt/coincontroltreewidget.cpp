// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/coincontroltreewidget.h>
#include <qt/coincontroldialog.h>

#include <QApplication>
#include <QClipboard>

CoinControlTreeWidget::CoinControlTreeWidget(QWidget *parent) :
    QTreeWidget(parent)
{
}

void CoinControlTreeWidget::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Space) {
        // Press spacebar -> toggle checkbox
        event->ignore();
        if (this->currentItem()) {
            int COLUMN_CHECKBOX = 0;
            this->currentItem()->setCheckState(COLUMN_CHECKBOX,
                ((this->currentItem()->checkState(COLUMN_CHECKBOX) == Qt::Checked) ?
                    Qt::Unchecked : Qt::Checked));
        }
    }
    else if (event->key() == Qt::Key_Escape) {
        // Press Escape -> close dialog
        event->ignore();
        CoinControlDialog *coinControlDialog = qobject_cast<CoinControlDialog*>(this->parentWidget());
        if (coinControlDialog) {
            coinControlDialog->done(QDialog::Accepted);
        } else {
            // Try to find the dialog in the parent hierarchy
            QWidget* parent = this->parentWidget();
            while (parent) {
                coinControlDialog = qobject_cast<CoinControlDialog*>(parent);
                if (coinControlDialog) {
                    coinControlDialog->done(QDialog::Accepted);
                    break;
                }
                parent = parent->parentWidget();
            }
        }
    }
    else if (event->key() == Qt::Key_C && (event->modifiers() & Qt::ControlModifier)) {
        // Ctrl+C -> copy selected item data to clipboard
        event->ignore();
        QTreeWidgetItem* item = this->currentItem();
        if (item) {
            // Copy all visible text from the current item, tab-separated
            QStringList columnData;
            for (int col = 0; col < this->columnCount(); ++col) {
                QString text = item->text(col);
                if (!text.isEmpty()) {
                    columnData.append(text);
                }
            }
            if (!columnData.isEmpty()) {
                QApplication::clipboard()->setText(columnData.join("\t"));
            }
        }
    }
    else {
        // Let the base class handle all other keys (including arrow keys)
        this->QTreeWidget::keyPressEvent(event);
    }
}

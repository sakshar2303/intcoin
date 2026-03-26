// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_QT_CSVMODELWRITER_H
#define INTCOIN_QT_CSVMODELWRITER_H

#include <QList>
#include <QObject>

QT_BEGIN_NAMESPACE
class QAbstractItemModel;
QT_END_NAMESPACE

namespace gui {

/**
 * Export a Qt table model to a CSV file.
 *
 * This is useful for analyzing or post-processing transaction data
 * or address lists in a spreadsheet application.
 *
 * Features:
 * - Proper CSV escaping (quotes, commas, newlines)
 * - Optional UTF-8 BOM for Excel compatibility
 * - Column selection and custom headers
 * - Works with any QAbstractItemModel (TransactionTableModel, AddressTableModel, etc.)
 *
 * Usage:
 * @code
 * CSVModelWriter writer(filename);
 * writer.setModel(model);
 * writer.addColumn("Date", TransactionTableModel::Date, Qt::DisplayRole);
 * writer.addColumn("Amount", TransactionTableModel::Amount, Qt::EditRole);
 * bool success = writer.write();
 * @endcode
 */
class CSVModelWriter : public QObject
{
    Q_OBJECT

public:
    /**
     * Construct a CSV writer for the given file.
     *
     * @param filename Path to the output file
     * @param parent Parent QObject
     */
    explicit CSVModelWriter(const QString& filename, QObject* parent = nullptr);

    /**
     * Set the model to export.
     *
     * @param model The Qt model to export (TransactionTableModel, AddressTableModel, etc.)
     */
    void setModel(const QAbstractItemModel* model);

    /**
     * Add a column to export.
     *
     * @param title Column header in the CSV output
     * @param column Column index in the model
     * @param role Qt data role to use (default: Qt::EditRole)
     */
    void addColumn(const QString& title, int column, int role = Qt::EditRole);

    /**
     * Enable or disable UTF-8 BOM (Byte Order Mark).
     *
     * When enabled, a BOM is written at the start of the file.
     * This helps Excel properly detect UTF-8 encoding.
     * Default: true
     *
     * @param enable true to write BOM, false otherwise
     */
    void setWriteBOM(bool enable);

    /**
     * Perform export of the model to CSV.
     *
     * @return true on success, false on error (file not writable, etc.)
     */
    bool write();

private:
    QString m_filename;
    const QAbstractItemModel* m_model{nullptr};
    bool m_writeBOM{true};

    struct Column {
        QString title;
        int column;
        int role;
    };
    QList<Column> m_columns;
};

} // namespace gui

#endif // INTCOIN_QT_CSVMODELWRITER_H

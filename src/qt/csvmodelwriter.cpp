// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <qt/csvmodelwriter.h>

#include <QAbstractItemModel>
#include <QFile>
#include <QTextStream>

namespace gui {

CSVModelWriter::CSVModelWriter(const QString& filename, QObject* parent)
    : QObject(parent)
    , m_filename(filename)
{
}

void CSVModelWriter::setModel(const QAbstractItemModel* model)
{
    m_model = model;
}

void CSVModelWriter::addColumn(const QString& title, int column, int role)
{
    Column col;
    col.title = title;
    col.column = column;
    col.role = role;

    m_columns.append(col);
}

void CSVModelWriter::setWriteBOM(bool enable)
{
    m_writeBOM = enable;
}

/**
 * Write a properly escaped CSV value.
 *
 * Per RFC 4180:
 * - Fields containing commas, quotes, or newlines must be enclosed in double quotes
 * - Double quotes within fields must be escaped as two double quotes
 *
 * We always quote for safety and consistency.
 */
static void writeValue(QTextStream& stream, const QString& value)
{
    QString escaped = value;
    // Escape double quotes by doubling them
    escaped.replace(QLatin1Char('"'), QLatin1String("\"\""));
    stream << QLatin1Char('"') << escaped << QLatin1Char('"');
}

/**
 * Write a comma separator.
 */
static void writeSeparator(QTextStream& stream)
{
    stream << QLatin1Char(',');
}

/**
 * Write a newline (CRLF per RFC 4180, but we use LF for cross-platform consistency).
 */
static void writeNewline(QTextStream& stream)
{
    stream << QLatin1Char('\n');
}

bool CSVModelWriter::write()
{
    QFile file(m_filename);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }

    QTextStream out(&file);

    // Set UTF-8 encoding
    out.setEncoding(QStringConverter::Utf8);

    // Write UTF-8 BOM if enabled (helps Excel detect encoding)
    if (m_writeBOM) {
        out << QChar(0xFEFF);
    }

    int numRows = 0;
    if (m_model) {
        numRows = m_model->rowCount();
    }

    // Write header row
    for (int i = 0; i < m_columns.size(); ++i) {
        if (i != 0) {
            writeSeparator(out);
        }
        writeValue(out, m_columns[i].title);
    }
    writeNewline(out);

    // Write data rows
    for (int row = 0; row < numRows; ++row) {
        for (int col = 0; col < m_columns.size(); ++col) {
            if (col != 0) {
                writeSeparator(out);
            }
            QVariant data = m_model->index(row, m_columns[col].column).data(m_columns[col].role);
            writeValue(out, data.toString());
        }
        writeNewline(out);
    }

    file.close();

    return file.error() == QFile::NoError;
}

} // namespace gui

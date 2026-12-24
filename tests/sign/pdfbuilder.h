// SPDX-License-Identifier: GPL-3.0-or-later
//
// Small documents of which the tests know every byte.
#pragma once

#include <QByteArray>
#include <QList>

#include <array>
#include <map>

inline QByteArray number(qsizetype value, int digits = 0)
{
    return QByteArray::number(value).rightJustified(digits, '0');
}

inline QByteArray entry(qsizetype position)
{
    return number(position, 10) + " 00000 n \n";
}

inline QByteArray streamOf(const QByteArray &data, const QByteArray &more = {})
{
    return "<< /Length " + number(data.size()) + ' ' + more + " >>\nstream\n" + data + "\nendstream";
}

/// Puts a document together, and remembers where everything is.
struct Builder {
    QByteArray pdf = "%PDF-1.7\n";
    std::map<int, qsizetype> positions;

    void add(int id, const QByteArray &body)
    {
        positions[id] = pdf.size();
        pdf += number(id) + " 0 obj\n" + body + "\nendobj\n";
    }

    /// A table with these objects from number 0 on, and the end of the file.
    void addTable(int count, const QByteArray &trailer)
    {
        const qsizetype start = pdf.size();
        pdf += "xref\n0 " + number(count) + "\n0000000000 65535 f \n";
        for (int id = 1; id < count; ++id)
            pdf += positions.contains(id) ? entry(positions[id]) : QByteArray("0000000000 00000 f \n");
        addEnd("trailer\n<< /Size " + number(count) + " /Root 1 0 R " + trailer + " >>\n", start);
    }

    /// A stream instead of a table. The entries are kind, second and third field.
    void addTableStream(int first, const QList<std::array<qsizetype, 3>> &entries, const QByteArray &more = {})
    {
        const qsizetype start = pdf.size();
        addEnd("20 0 obj\n" + tableStream(first, entries, "/Root 1 0 R " + more) + "\nendobj\n", start);
    }

    static QByteArray tableStream(int first, const QList<std::array<qsizetype, 3>> &entries, const QByteArray &more)
    {
        QByteArray data;
        for (const auto &[kind, second, third] : entries) {
            const char row[] = {char(kind), char(second >> 8), char(second), char(third)};
            data.append(row, sizeof row);
        }
        return streamOf(data, "/Type /XRef /Size 21 /W [1 2 1] /Index [" + number(first) + ' ' + number(entries.size())
                                  + "] " + more);
    }

private:
    void addEnd(const QByteArray &index, qsizetype start)
    {
        pdf += index + "startxref\n" + number(start) + "\n%%EOF\n";
    }
};

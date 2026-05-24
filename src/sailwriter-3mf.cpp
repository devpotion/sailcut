/*
 * Copyright (C) Robert Lainé & Jeremy Lainé
 * See AUTHORS file for a full list of contributors.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */

#include "sailwriter-3mf.h"

#include <QByteArray>
#include <QFile>
#include <QString>
#include <QStringList>
#include <QVector>

// ---------------------------------------------------------------------------
//  Minimal ZIP writer (stored, no compression) used to produce the .3mf
//  archive without pulling in an external zip library.
//  The 3MF spec requires only the Content_Types and the model file; we keep
//  it deliberately simple.
// ---------------------------------------------------------------------------

namespace {

// CRC32 lookup table — computed once, no external dependency (no zlib needed).
static const quint32 *crc32Table()
{
    static quint32 table[256];
    static bool initialised = false;
    if (!initialised) {
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        initialised = true;
    }
    return table;
}

// Helper: little-endian serialisation
static void appendU16(QByteArray &ba, quint16 v)
{
    ba.append(char(v & 0xFF));
    ba.append(char((v >> 8) & 0xFF));
}
static void appendU32(QByteArray &ba, quint32 v)
{
    ba.append(char(v & 0xFF));
    ba.append(char((v >> 8) & 0xFF));
    ba.append(char((v >> 16) & 0xFF));
    ba.append(char((v >> 24) & 0xFF));
}

struct ZipEntry {
    QString   name;
    QByteArray data;
    quint32   crc32;
    quint32   localHeaderOffset;
};

static quint32 crc32ofBytes(const QByteArray &data)
{
    const quint32 *table = crc32Table();
    quint32 crc = 0xFFFFFFFFu;
    for (char ch : data)
        crc = table[(crc ^ static_cast<quint8>(ch)) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

// Write a stored (method=0) local file header + data, return offset before writing
static void writeLocalEntry(QByteArray &zip, ZipEntry &e)
{
    e.localHeaderOffset = static_cast<quint32>(zip.size());
    e.crc32 = crc32ofBytes(e.data);

    QByteArray nameBytes = e.name.toUtf8();

    // Local file header signature
    zip.append("\x50\x4b\x03\x04", 4);
    appendU16(zip, 20);                          // version needed
    appendU16(zip, 0);                           // general purpose bit flag
    appendU16(zip, 0);                           // compression method: stored
    appendU16(zip, 0);                           // last mod time
    appendU16(zip, 0);                           // last mod date
    appendU32(zip, e.crc32);
    appendU32(zip, static_cast<quint32>(e.data.size())); // compressed size
    appendU32(zip, static_cast<quint32>(e.data.size())); // uncompressed size
    appendU16(zip, static_cast<quint16>(nameBytes.size()));
    appendU16(zip, 0);                           // extra field length
    zip.append(nameBytes);
    zip.append(e.data);
}

static void writeCentralDirectory(QByteArray &zip, const QList<ZipEntry> &entries)
{
    quint32 cdOffset = static_cast<quint32>(zip.size());
    quint32 cdSize   = 0;

    for (const ZipEntry &e : entries) {
        QByteArray nameBytes = e.name.toUtf8();
        quint32 before = static_cast<quint32>(zip.size());

        zip.append("\x50\x4b\x01\x02", 4);      // central dir signature
        appendU16(zip, 20);                      // version made by
        appendU16(zip, 20);                      // version needed
        appendU16(zip, 0);                       // general purpose bit flag
        appendU16(zip, 0);                       // compression method: stored
        appendU16(zip, 0);                       // last mod time
        appendU16(zip, 0);                       // last mod date
        appendU32(zip, e.crc32);
        appendU32(zip, static_cast<quint32>(e.data.size()));
        appendU32(zip, static_cast<quint32>(e.data.size()));
        appendU16(zip, static_cast<quint16>(nameBytes.size()));
        appendU16(zip, 0);                       // extra field length
        appendU16(zip, 0);                       // file comment length
        appendU16(zip, 0);                       // disk number start
        appendU16(zip, 0);                       // internal attributes
        appendU32(zip, 0);                       // external attributes
        appendU32(zip, e.localHeaderOffset);
        zip.append(nameBytes);

        cdSize += static_cast<quint32>(zip.size()) - before;
    }

    // End of central directory record
    zip.append("\x50\x4b\x05\x06", 4);
    appendU16(zip, 0);                           // disk number
    appendU16(zip, 0);                           // disk with start of cd
    appendU16(zip, static_cast<quint16>(entries.size()));
    appendU16(zip, static_cast<quint16>(entries.size()));
    appendU32(zip, cdSize);
    appendU32(zip, cdOffset);
    appendU16(zip, 0);                           // comment length
}

} // anonymous namespace


// ---------------------------------------------------------------------------
//  Triangulation helpers
// ---------------------------------------------------------------------------

void CSailWriter3mf::triangulatePanel(const CPanel &panel,
                                      QStringList &vertices,
                                      QList<QVector<int>> &triangles,
                                      int &offset) const
{
    const CSide &top   = panel.top;
    const CSide &btm   = panel.bottom;
    const CSide &left  = panel.left;
    const CSide &right = panel.right;

    auto addVertex = [&](const CPoint3d &p) {
        // 3MF uses millimetres; Sailcut works in mm already.
        vertices.append(QString("%1 %2 %3")
                            .arg(p.x(), 0, 'f', 4)
                            .arg(p.y(), 0, 'f', 4)
                            .arg(p.z(), 0, 'f', 4));
    };

    auto addTriangle = [&](int a, int b, int c) {
        triangles.append({a + offset, b + offset, c + offset});
    };

    int base = 0; // local vertex index accumulator

    // --- left triangle fan ---
    // Centre point of the left edge
    CPoint3d leftCentre = (left[0] + left[left.size() - 1]) * 0.5;
    addVertex(leftCentre);
    int leftCentreIdx = base++;

    for (unsigned int i = 0; i < left.size(); i++) {
        addVertex(left[i]);
        base++;
    }
    // Fan triangles: centre, left[i-1], left[i]
    for (unsigned int i = 1; i < left.size(); i++) {
        addTriangle(leftCentreIdx, leftCentreIdx + i, leftCentreIdx + i + 1);
    }

    // --- panel body: triangle strip between top and bottom ---
    // top[i] and btm[i] must have the same size (they do in Sailcut)
    int topBase = base;
    for (unsigned int i = 0; i < top.size(); i++) {
        addVertex(top[i]);
        base++;
    }
    int btmBase = base;
    for (unsigned int i = 0; i < btm.size(); i++) {
        addVertex(btm[i]);
        base++;
    }
    for (unsigned int i = 1; i < top.size(); i++) {
        addTriangle(topBase + i - 1, btmBase + i - 1, topBase + i);
        addTriangle(topBase + i,     btmBase + i - 1, btmBase + i);
    }

    // --- right triangle fan ---
    CPoint3d rightCentre = (right[0] + right[right.size() - 1]) * 0.5;
    addVertex(rightCentre);
    int rightCentreIdx = base++;

    for (unsigned int i = 0; i < right.size(); i++) {
        addVertex(right[i]);
        base++;
    }
    for (unsigned int i = 1; i < right.size(); i++) {
        addTriangle(rightCentreIdx, rightCentreIdx + i, rightCentreIdx + i + 1);
    }

    offset += base;
}


// ---------------------------------------------------------------------------
//  Main write() entry point
// ---------------------------------------------------------------------------

void CSailWriter3mf::write(const CPanelGroup &sail, const QString &filename) const
{
    // --- Build the 3MF XML model ---
    QString xml;
    xml += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml += "<model unit=\"millimeter\" xml:lang=\"en-US\"\n";
    xml += "       xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n";
    xml += "  <resources>\n";

    // One mesh object per panel
    for (unsigned int pn = 0; pn < sail.size(); pn++) {
        const CPanel &panel = sail[pn];

        QStringList       vertices;
        QList<QVector<int>> triangles;
        int offset = 0;
        triangulatePanel(panel, vertices, triangles, offset);

        QString panelName = QString::fromStdString(panel.label.name);
        if (panelName.isEmpty())
            panelName = QString("panel_%1").arg(pn + 1);

        xml += QString("    <object id=\"%1\" name=\"%2\" type=\"model\">\n")
                   .arg(pn + 1)
                   .arg(panelName.toHtmlEscaped());
        xml += "      <mesh>\n";
        xml += "        <vertices>\n";
        for (const QString &v : vertices)
            xml += QString("          <vertex x=\"%1\" y=\"%2\" z=\"%3\"/>\n")
                       .arg(v.section(' ', 0, 0))
                       .arg(v.section(' ', 1, 1))
                       .arg(v.section(' ', 2, 2));
        xml += "        </vertices>\n";
        xml += "        <triangles>\n";
        for (const QVector<int> &t : triangles)
            xml += QString("          <triangle v1=\"%1\" v2=\"%2\" v3=\"%3\"/>\n")
                       .arg(t[0]).arg(t[1]).arg(t[2]);
        xml += "        </triangles>\n";
        xml += "      </mesh>\n";
        xml += "    </object>\n";
    }

    xml += "  </resources>\n";
    xml += "  <build>\n";
    for (unsigned int pn = 0; pn < sail.size(); pn++)
        xml += QString("    <item objectid=\"%1\"/>\n").arg(pn + 1);
    xml += "  </build>\n";
    xml += "</model>\n";

    // Content_Types (mandatory for 3MF)
    QString contentTypes =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">\n"
        "  <Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>\n"
        "  <Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/>\n"
        "</Types>\n";

    // .rels (mandatory)
    QString rels =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">\n"
        "  <Relationship Target=\"/3D/3dmodel.model\""
        " Id=\"rel0\""
        " Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/>\n"
        "</Relationships>\n";

    // --- Assemble ZIP ---
    QList<ZipEntry> entries;

    ZipEntry eTypes;
    eTypes.name = "[Content_Types].xml";
    eTypes.data = contentTypes.toUtf8();
    entries.append(eTypes);

    ZipEntry eRels;
    eRels.name = "_rels/.rels";
    eRels.data = rels.toUtf8();
    entries.append(eRels);

    ZipEntry eModel;
    eModel.name = "3D/3dmodel.model";
    eModel.data = xml.toUtf8();
    entries.append(eModel);

    QByteArray zip;
    for (ZipEntry &e : entries)
        writeLocalEntry(zip, e);
    writeCentralDirectory(zip, entries);

    // --- Write to disk ---
    QFile file(filename);
    if (!file.open(QIODevice::WriteOnly))
        throw write_error("CSailWriter3mf::write : unable to write to specified file");
    if (file.write(zip) != zip.size()) {
        file.close();
        throw write_error("CSailWriter3mf::write : write error");
    }
    file.close();
}
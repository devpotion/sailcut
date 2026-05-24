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

#ifndef SAILWRITER_3MF_H
#define SAILWRITER_3MF_H

#include "filewriter.h"
#include "sailcpp/panelgroup.h"

/** A class used to write a CPanelGroup to a 3MF file.
 *
 *  The 3MF format (3D Manufacturing Format) is a ZIP archive containing
 *  an XML model file. It is natively supported by Fusion 360, FreeCAD,
 *  PrusaSlicer and most modern CAD tools, making it a better alternative
 *  to DXF R12 3DFACE entities for 3D sail geometry.
 *
 *  Each panel is exported as a separate mesh object (triangle strip from
 *  top/bottom sides + triangle fans for left/right sides), one object
 *  per panel with the panel label as its name.
 *
 * @ingroup FileIo
 */
class CSailWriter3mf : public CFileWriter<CPanelGroup>
{
public:
    CSailWriter3mf() : CFileWriter<CPanelGroup>(".3mf", "3MF files") {}

    void write(const CPanelGroup &sail, const QString &filename) const override;

private:
    /** Triangulate a single panel and append vertices/triangles to the provided lists.
     *
     * @param panel     the panel to triangulate
     * @param vertices  output list of vertex coordinate strings "x y z"
     * @param triangles output list of triangle index triples
     * @param offset    current vertex offset (updated on return)
     */
    void triangulatePanel(const CPanel &panel,
                          QStringList &vertices,
                          QList<QVector<int>> &triangles,
                          int &offset) const;
};

#endif // SAILWRITER_3MF_H
// Modified for POCA by the POKY team on 2026-12-25.
/*
 * Copyright 2000-2015 Rochus Keller <mailto:rkeller@nmr.ch>
 *
 * This file is part of the CARA (Computer Aided Resonance Assignment,
 * see <http://cara.nmr.ch/>) NMR Application Framework (NAF) library.
 *
 * The following is the license that applies to this copy of the
 * library. For a license to use the library under conditions
 * other than those described here, please email to rkeller@nmr.ch.
 *
 * GNU General Public License Usage
 * This file may be used under the terms of the GNU General Public
 * License (GPL) versions 2.0 or 3.0 as published by the Free Software
 * Foundation and appearing in the file LICENSE.GPL included in
 * the packaging of this file. Please review the following information
 * to ensure GNU General Public Licensing requirements will be met:
 * http://www.fsf.org/licensing/licenses/info/GPLv2.html and
 * http://www.gnu.org/copyleft/gpl.html.
 */

#include "XmlHandler.h"
#include <QFile>
#include <QFileInfo>
#include <QXmlStreamReader>
using namespace Xml;

bool XmlHandler::read(QXmlStreamReader& xml)
{
    xml.setNamespaceProcessing(false);
    while( !xml.atEnd() )
    {
        bool ok = true;
        switch( xml.readNext() )
        {
        case QXmlStreamReader::StartElement:
            {
                Atts atts;
                const QXmlStreamAttributes attrs = xml.attributes();
                foreach( const QXmlStreamAttribute& attr, attrs )
                    if( !attr.value().isEmpty() )
                        atts[attr.qualifiedName().toUtf8()] = attr.value().toUtf8();
                ok = startElement(xml.qualifiedName().toUtf8(), atts);
                break;
            }
        case QXmlStreamReader::EndElement:
            ok = endElement(xml.qualifiedName().toUtf8());
            break;
        case QXmlStreamReader::Characters:
            ok = characters(xml.text().toUtf8());
            break;
        default:
            break;
        }
        if( !ok )
        {
            d_error = QString("Validation error at %1/%2:\n%3")
                    .arg(xml.lineNumber()).arg(xml.columnNumber()).arg(d_error);
            return false;
        }
        if( !d_error.isEmpty() )
            return false;
    }
    if( xml.hasError() )
    {
        d_error = QString("Syntax error at %1/%2:\n%3")
                .arg(xml.lineNumber()).arg(xml.columnNumber()).arg(xml.errorString());
        return false;
    }
    return true;
}

bool XmlHandler::parse( const char* fileName )
{
	d_error = "";

	QFileInfo info( fileName );
	if( !info.exists() )
	{
		d_error = QString::asprintf( "File '%s' doesn't exist", fileName );
		return false;
	}
    QFile file( fileName );
	if( !file.open( QIODevice::ReadOnly ) )
	{
		d_error = QString::asprintf( "Cannot open file '%s'", fileName );
		return false;
	}
    QXmlStreamReader xml(&file);
    return read(xml);
}

bool XmlHandler::parseString( const char* xml )
{
	d_error = "";

    const QByteArray data(xml);
    QXmlStreamReader reader(data);
    return read(reader);
}

bool XmlHandler::characters( const QByteArray& )
{
	return true;
}

bool XmlHandler::endElement( Root::SymbolString name )
{
	return true;
}

bool XmlHandler::startElement( Root::SymbolString name, const Atts& atts )
{
	return true;
}

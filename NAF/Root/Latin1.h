// POCA Copyright (c) 2026, The Regents of The University of Colorado
#ifndef ROOT_LATIN1_H
#define ROOT_LATIN1_H

// Strings are UTF-8 inside the program. Files are ISO-8859-1, as CARA wrote them.
// Use these two functions where text crosses that boundary.

#include <QByteArray>
#include <QString>

namespace Root
{
	// Length of the well formed UTF-8 sequence at s, or 0
	inline int utf8Sequence( const uchar* s, qsizetype len )
	{
		if( s[0] < 0x80 )
			return 1;
		const int n = s[0] >= 0xc2 && s[0] <= 0xdf ? 2 : s[0] >= 0xe0 && s[0] <= 0xef ? 3 :
			s[0] >= 0xf0 && s[0] <= 0xf4 ? 4 : 0;
		if( n == 0 || n > len )
			return 0;
		for( int i = 1; i < n; i++ )
			if( ( s[i] & 0xc0 ) != 0x80 )
				return 0;
		// overlong forms, surrogates and code points beyond U+10FFFF
		if( ( s[0] == 0xe0 && s[1] < 0xa0 ) || ( s[0] == 0xed && s[1] > 0x9f ) ||
			( s[0] == 0xf0 && s[1] < 0x90 ) || ( s[0] == 0xf4 && s[1] > 0x8f ) )
			return 0;
		return n;
	}

	inline bool isUtf8( const char* str, qsizetype len )
	{
		const uchar* s = reinterpret_cast<const uchar*>( str );
		for( qsizetype i = 0; i < len; )
		{
			const int n = utf8Sequence( s + i, len - i );
			if( n == 0 )
				return false;
			i += n;
		}
		return true;
	}

	// Scripts can hand over ISO-8859-1 bytes, e.g. read from an old file.
	// Returns UTF-8, taking every byte that is not part of UTF-8 as ISO-8859-1.
	inline QByteArray repairUtf8( const char* str, qsizetype len = -1 )
	{
		if( len < 0 )
			len = qstrlen( str );
		if( isUtf8( str, len ) )
			return QByteArray( str, len );
		const uchar* s = reinterpret_cast<const uchar*>( str );
		QByteArray res;
		for( qsizetype i = 0; i < len; )
		{
			const int n = utf8Sequence( s + i, len - i );
			if( n == 0 )
			{
				res += char( 0xc0 | ( s[i] >> 6 ) );
				res += char( 0x80 | ( s[i] & 0x3f ) );
				i++;
			}else
			{
				res.append( str + i, n );
				i += n;
			}
		}
		return res;
	}

	// UTF-8 to file bytes. Characters outside ISO-8859-1 become numeric
	// character references if the file is XML, and '?' otherwise.
	inline QByteArray toFile( const char* utf8, qsizetype len = -1, bool xml = false )
	{
		const QString s = QString::fromUtf8( repairUtf8( utf8, len ) );
		if( !xml )
			return s.toLatin1();
		QByteArray res;
		res.reserve( s.size() );
		for( qsizetype i = 0; i < s.size(); i++ )
		{
			uint c = s[i].unicode();
			if( c <= 0xff )
			{
				res += char(c);
				continue;
			}
			if( s[i].isHighSurrogate() && i + 1 < s.size() && s[i+1].isLowSurrogate() )
			{
				c = QChar::surrogateToUcs4( s[i], s[i+1] );
				i++;
			}
			res += "&#x" + QByteArray::number( c, 16 ) + ';';
		}
		return res;
	}

	// File bytes to UTF-8
	inline QByteArray fromFile( const char* latin1, qsizetype len = -1 )
	{
		return QString::fromLatin1( latin1, len ).toUtf8();
	}
}

#endif

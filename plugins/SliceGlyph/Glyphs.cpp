#include "Glyphs.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <unordered_map>

namespace glyphs
{
const char* const STYLE_NAMES[ STYLE_COUNT ] = { "Futhark", "Bindrune", "Rune Circle", "Stave", "Ogham", "Circuit",
	                                             "Chip", "Sigil", "Constellation", "Maze", "HUD", "Mix",
	                                             "Alchemy", "Hexagram", "Sacred", "Mandala", "Spiro", "Script",
	                                             "Truchet", "Hex", "Lightning", "Topo" };

namespace
{
const float PI       = 3.14159265f;
const float TAU      = 6.28318531f;
const float NO_STAVE = 99.0f;

// PCG-style generator: the same seed always gives the same sequence.
struct Rng
{
	uint32_t state;
	explicit Rng( uint32_t seed ) : state( seed * 747796405u + 2891336453u )
	{
		Next();
	}
	uint32_t Next()
	{
		state      = state * 747796405u + 2891336453u;
		uint32_t w = ( ( state >> ( ( state >> 28u ) + 4u ) ) ^ state ) * 277803737u;
		return ( w >> 22u ) ^ w;
	}
	float Uniform()
	{
		return (float)( Next() >> 8 ) / 16777216.0f;
	}
	float Range( float low, float high )
	{
		return low + ( high - low ) * Uniform();
	}
	int Int( int count )
	{
		return (int)( Next() % (uint32_t)count );
	}
	bool Chance( float p )
	{
		return Uniform() < p;
	}
};

struct Vec
{
	float x, y;
};

// Collects strokes through a placement: mirror, scale, rotation, then offset; then the base
// placement, which puts a whole symbol somewhere: scale, then offset.
class Builder
{
public:
	std::vector< Prim > prims;

	void Place( float scale_ = 1.0f, float angle_ = 0.0f, float x = 0.0f, float y = 0.0f, bool mirror_ = false )
	{
		scale  = scale_;
		angle  = angle_;
		offset = { x, y };
		mirror = mirror_;
	}
	void SetBase( float x = 0.0f, float y = 0.0f, float scale_ = 1.0f )
	{
		baseOffset = { x, y };
		baseScale  = scale_;
	}
	void Path( const std::vector< Vec >& points )
	{
		for( size_t i = 0; i + 1 < points.size(); ++i )
			Line( points[ i ].x, points[ i ].y, points[ i + 1 ].x, points[ i + 1 ].y );
	}
	void Line( float x0, float y0, float x1, float y1 )
	{
		Vec a = Map( x0, y0 ), b = Map( x1, y1 );
		prims.push_back( { a.x, a.y, b.x, b.y, 0.0f, LINE } );
	}
	// x, y pairs, shifted by dx.
	void Polyline( const std::vector< float >& points, float dx = 0.0f, bool closed = false )
	{
		size_t n = points.size() / 2;
		for( size_t i = 0; i + 1 < n; ++i )
			Line( points[ 2 * i ] + dx, points[ 2 * i + 1 ], points[ 2 * i + 2 ] + dx, points[ 2 * i + 3 ] );
		if( closed && n > 2 )
			Line( points[ 2 * n - 2 ] + dx, points[ 2 * n - 1 ], points[ 0 ] + dx, points[ 1 ] );
	}
	void Arc( float x, float y, float r, float from, float to )
	{
		Vec c = Map( x, y );
		prims.push_back( { c.x, c.y, MapAngle( from ), MapAngle( to ), r * scale * baseScale, ARC } );
	}
	void Ring( float x, float y, float r )
	{
		Arc( x, y, r, 0.0f, TAU );
	}
	void Dot( float x, float y, float r )
	{
		Vec c = Map( x, y );
		prims.push_back( { c.x, c.y, 0.0f, 0.0f, r * scale * baseScale, DOT } );
	}

private:
	Vec Map( float x, float y ) const
	{
		if( mirror )
			x = -x;
		x *= scale;
		y *= scale;
		float c = std::cos( angle ), s = std::sin( angle );
		return { ( c * x - s * y + offset.x ) * baseScale + baseOffset.x, ( s * x + c * y + offset.y ) * baseScale + baseOffset.y };
	}
	float MapAngle( float a ) const
	{
		return ( mirror ? PI - a : a ) + angle;
	}

	float scale  = 1.0f;
	float angle  = 0.0f;
	Vec offset   = { 0.0f, 0.0f };
	bool mirror  = false;
	float baseScale = 1.0f;
	Vec baseOffset  = { 0.0f, 0.0f };
};

// ---- Shape tools ----

struct Circle
{
	Vec centre;
	float radius;
};

Vec FieldPoint( const Field& f, int i, int j )
{
	return { f.x0 + (float)i * f.step, f.y0 + (float)j * f.step };
}

// Largest circle inside the shape that keeps clear of the taken ones; radius 0 if none.
Circle Largest( const Field& f, const std::vector< Circle >& taken )
{
	Circle best = { { 0.0f, 0.0f }, 0.0f };
	for( int j = 0; j < f.rows; ++j )
		for( int i = 0; i < f.cols; ++i )
		{
			float r = f.values[ (size_t)j * f.cols + i ];
			if( r <= best.radius )
				continue;
			Vec p = FieldPoint( f, i, j );
			for( const Circle& c : taken )
				r = std::min( r, std::hypot( p.x - c.centre.x, p.y - c.centre.y ) - c.radius );
			if( r > best.radius )
				best = { p, r };
		}
	return best;
}

// Typical half thickness of the shape: three times its mean depth (a disc's radius), at most its deepest point.
float Thickness( const Field& f )
{
	double sum = 0.0;
	int inside = 0;
	float deepest = 0.0f;
	for( float v : f.values )
		if( v > 0.0f )
		{
			sum += v;
			++inside;
			deepest = std::max( deepest, v );
		}
	return inside == 0 ? 0.0f : std::min( deepest, 3.0f * (float)( sum / inside ) );
}

float Area( const Field& f )
{
	int inside = 0;
	for( float v : f.values )
		inside += v > 0.0f;
	return (float)inside * f.step * f.step;
}

// Unit vector pointing out of the shape at p.
Vec Outward( const Field& f, Vec p )
{
	float e  = f.step * 0.5f;
	float gx = f.At( p.x + e, p.y ) - f.At( p.x - e, p.y );
	float gy = f.At( p.x, p.y + e ) - f.At( p.x, p.y - e );
	float n  = std::max( std::hypot( gx, gy ), 1e-9f );
	return { -gx / n, -gy / n };
}

// Drops the points within epsilon of the line through their neighbours (Ramer-Douglas-Peucker).
void Simplify( const std::vector< Vec >& points, size_t first, size_t last, float epsilon, std::vector< Vec >& out )
{
	float worst = 0.0f;
	size_t index = first;
	Vec a = points[ first ], b = points[ last ];
	float abx = b.x - a.x, aby = b.y - a.y;
	float ab2 = std::max( abx * abx + aby * aby, 1e-12f );
	for( size_t i = first + 1; i < last; ++i )
	{
		float t = std::min( std::max( ( ( points[ i ].x - a.x ) * abx + ( points[ i ].y - a.y ) * aby ) / ab2, 0.0f ), 1.0f );
		float d = std::hypot( points[ i ].x - a.x - abx * t, points[ i ].y - a.y - aby * t );
		if( d > worst )
		{
			worst = d;
			index = i;
		}
	}
	if( worst > epsilon )
	{
		Simplify( points, first, index, epsilon, out );
		Simplify( points, index, last, epsilon, out );
	}
	else
		out.push_back( b );
}

// Lines where the distance to the outline is level, as polylines (a closed one ends on its start).
std::vector< std::vector< Vec > > Contours( const Field& f, float level )
{
	auto V = [ & ]( int i, int j ) { return f.values[ (size_t)j * f.cols + i ] - level; };
	// Edge ids: 2 per grid point, its edge to the right then its edge upwards.
	auto Crossing = [ & ]( int id ) -> Vec {
		int cell = id / 2, i = cell % f.cols, j = cell / f.cols;
		bool up  = id % 2 == 1;
		float a  = V( i, j ), b = up ? V( i, j + 1 ) : V( i + 1, j );
		float t  = a / ( a - b );
		return up ? Vec{ f.x0 + (float)i * f.step, f.y0 + ( (float)j + t ) * f.step } : Vec{ f.x0 + ( (float)i + t ) * f.step, f.y0 + (float)j * f.step };
	};
	std::vector< std::pair< int, int > > segments;
	for( int j = 0; j + 1 < f.rows; ++j )
		for( int i = 0; i + 1 < f.cols; ++i )
		{
			float v0 = V( i, j ), v1 = V( i + 1, j ), v2 = V( i + 1, j + 1 ), v3 = V( i, j + 1 );
			int code = ( v0 > 0.0f ) | ( v1 > 0.0f ) << 1 | ( v2 > 0.0f ) << 2 | ( v3 > 0.0f ) << 3;
			int e0 = ( j * f.cols + i ) * 2;           // bottom
			int e1 = ( j * f.cols + i + 1 ) * 2 + 1;   // right
			int e2 = ( ( j + 1 ) * f.cols + i ) * 2;   // top
			int e3 = ( j * f.cols + i ) * 2 + 1;       // left
			bool centre = v0 + v1 + v2 + v3 > 0.0f;
			switch( code )
			{
			case 1: case 14: segments.push_back( { e3, e0 } ); break;
			case 2: case 13: segments.push_back( { e0, e1 } ); break;
			case 3: case 12: segments.push_back( { e3, e1 } ); break;
			case 4: case 11: segments.push_back( { e1, e2 } ); break;
			case 6: case 9: segments.push_back( { e0, e2 } ); break;
			case 7: case 8: segments.push_back( { e2, e3 } ); break;
			case 5:
				if( centre )
					segments.insert( segments.end(), { { e0, e1 }, { e2, e3 } } );
				else
					segments.insert( segments.end(), { { e3, e0 }, { e1, e2 } } );
				break;
			case 10:
				if( centre )
					segments.insert( segments.end(), { { e3, e0 }, { e1, e2 } } );
				else
					segments.insert( segments.end(), { { e0, e1 }, { e2, e3 } } );
				break;
			default: break;
			}
		}

	// Chain the segments through their shared edges.
	std::unordered_map< int, std::vector< int > > byEdge;
	for( int s = 0; s < (int)segments.size(); ++s )
	{
		byEdge[ segments[ s ].first ].push_back( s );
		byEdge[ segments[ s ].second ].push_back( s );
	}
	std::vector< char > used( segments.size(), 0 );
	std::vector< std::vector< Vec > > lines;
	for( size_t s0 = 0; s0 < segments.size(); ++s0 )
	{
		if( used[ s0 ] )
			continue;
		used[ s0 ] = 1;
		std::deque< int > ids = { segments[ s0 ].first, segments[ s0 ].second };
		for( int side = 0; side < 2; ++side )
		{
			bool front = side == 1;
			while( true )
			{
				int end  = front ? ids.front() : ids.back();
				int next = -1;
				for( int s : byEdge[ end ] )
					if( !used[ s ] )
					{
						next = s;
						break;
					}
				if( next < 0 )
					break;
				used[ next ] = 1;
				int other = segments[ next ].first == end ? segments[ next ].second : segments[ next ].first;
				if( front )
					ids.push_front( other );
				else
					ids.push_back( other );
			}
		}
		std::vector< Vec > points;
		for( int id : ids )
			points.push_back( Crossing( id ) );
		std::vector< Vec > line = { points.front() };
		Simplify( points, 0, points.size() - 1, f.step * 0.25f, line );
		if( line.size() >= 2 )
			lines.push_back( std::move( line ) );
	}
	return lines;
}

float Length( const std::vector< Vec >& line )
{
	float length = 0.0f;
	for( size_t i = 0; i + 1 < line.size(); ++i )
		length += std::hypot( line[ i + 1 ].x - line[ i ].x, line[ i + 1 ].y - line[ i ].y );
	return length;
}

// The point at distance s along the line, and its direction there.
Vec PointAlong( const std::vector< Vec >& line, float s, Vec* direction = nullptr )
{
	for( size_t i = 0; i + 1 < line.size(); ++i )
	{
		float dx = line[ i + 1 ].x - line[ i ].x, dy = line[ i + 1 ].y - line[ i ].y;
		float l  = std::hypot( dx, dy );
		if( s <= l || i + 2 == line.size() )
		{
			float t = l > 0.0f ? std::min( s / l, 1.0f ) : 0.0f;
			if( direction )
				*direction = l > 0.0f ? Vec{ dx / l, dy / l } : Vec{ 1.0f, 0.0f };
			return { line[ i ].x + dx * t, line[ i ].y + dy * t };
		}
		s -= l;
	}
	if( direction )
		*direction = { 1.0f, 0.0f };
	return line.front();
}

// The part of the line from s0 to s1 along it.
std::vector< Vec > Piece( const std::vector< Vec >& line, float s0, float s1 )
{
	std::vector< Vec > piece = { PointAlong( line, s0 ) };
	float along = 0.0f;
	for( size_t i = 0; i + 1 < line.size(); ++i )
	{
		along += std::hypot( line[ i + 1 ].x - line[ i ].x, line[ i + 1 ].y - line[ i ].y );
		if( along > s0 && along < s1 )
			piece.push_back( line[ i + 1 ] );
	}
	piece.push_back( PointAlong( line, s1 ) );
	return piece;
}

// The 24 runes of the Elder Futhark, as polylines in x -0.5 to 0.5, y -1 to 1.
struct Rune
{
	float staveX;// x of its vertical stave, NO_STAVE without one
	std::vector< std::vector< float > > strokes;
};

const std::vector< Rune >& Runes()
{
	static const std::vector< Rune > runes = {
		{ -0.3f, { { -0.3f, -1, -0.3f, 1 }, { -0.3f, 0.4f, 0.3f, 0.9f }, { -0.3f, -0.1f, 0.3f, 0.4f } } },// fehu
		{ -0.3f, { { -0.3f, -1, -0.3f, 1, 0.3f, 0.4f, 0.3f, -1 } } },                                  // uruz
		{ -0.2f, { { -0.2f, -1, -0.2f, 1 }, { -0.2f, 0.5f, 0.3f, 0, -0.2f, -0.5f } } },               // thurisaz
		{ -0.3f, { { -0.3f, -1, -0.3f, 1, 0.3f, 0.5f }, { -0.3f, 0.5f, 0.3f, 0 } } },                 // ansuz
		{ -0.3f, { { -0.3f, -1, -0.3f, 1, 0.3f, 0.5f, -0.3f, 0, 0.3f, -1 } } },                       // raidho
		{ NO_STAVE, { { 0.3f, 0.6f, -0.3f, 0, 0.3f, -0.6f } } },                                       // kaunan
		{ NO_STAVE, { { -0.5f, -1, 0.5f, 1 }, { -0.5f, 1, 0.5f, -1 } } },                              // gebo
		{ -0.3f, { { -0.3f, -1, -0.3f, 1, 0.3f, 0.6f, -0.3f, 0.2f } } },                               // wunjo
		{ -0.35f, { { -0.35f, -1, -0.35f, 1 }, { 0.35f, -1, 0.35f, 1 }, { -0.35f, 0.3f, 0.35f, -0.3f } } },// hagalaz
		{ 0.0f, { { 0, -1, 0, 1 }, { -0.35f, 0.3f, 0.35f, -0.3f } } },                                  // naudiz
		{ 0.0f, { { 0, -1, 0, 1 } } },                                                                   // isaz
		{ NO_STAVE, { { -0.1f, 0.8f, -0.45f, 0.35f, -0.1f, -0.1f }, { 0.1f, 0.1f, 0.45f, -0.35f, 0.1f, -0.8f } } },// jera
		{ 0.0f, { { -0.35f, -0.7f, 0, -1, 0, 1, 0.35f, 0.7f } } },                                      // eihwaz
		{ -0.3f, { { 0.4f, 0.9f, 0.1f, 0.6f, -0.3f, 1, -0.3f, -1, 0.1f, -0.6f, 0.4f, -0.9f } } },       // perthro
		{ 0.0f, { { 0, -1, 0, 1 }, { -0.4f, 0.8f, 0, 0.2f, 0.4f, 0.8f } } },                            // algiz
		{ NO_STAVE, { { 0.3f, 1, -0.3f, 0.35f, 0.3f, -0.35f, -0.3f, -1 } } },                           // sowilo
		{ 0.0f, { { 0, -1, 0, 1 }, { -0.4f, 0.5f, 0, 1, 0.4f, 0.5f } } },                               // tiwaz
		{ -0.3f, { { -0.3f, -1, -0.3f, 1, 0.3f, 0.5f, -0.3f, 0, 0.3f, -0.5f, -0.3f, -1 } } },           // berkanan
		{ -0.35f, { { -0.35f, -1, -0.35f, 1, 0, 0.4f, 0.35f, 1, 0.35f, -1 } } },                        // ehwaz
		{ -0.35f, { { -0.35f, -1, -0.35f, 1, 0.35f, 0.2f }, { 0.35f, -1, 0.35f, 1, -0.35f, 0.2f } } },  // mannaz
		{ -0.2f, { { -0.2f, -1, -0.2f, 1, 0.3f, 0.5f } } },                                             // laguz
		{ NO_STAVE, { { 0, 0.6f, 0.4f, 0, 0, -0.6f, -0.4f, 0, 0, 0.6f } } },                            // ingwaz
		{ NO_STAVE, { { -0.45f, 1, -0.45f, -1, 0.45f, 1, 0.45f, -1, -0.45f, 1 } } },                    // dagaz
		{ NO_STAVE, { { -0.4f, -0.8f, 0.4f, 0.4f, 0, 1, -0.4f, 0.4f, 0.4f, -0.8f } } },                 // othala
	};
	return runes;
}

const Rune& RandomRune( Rng& rng )
{
	return Runes()[ rng.Int( (int)Runes().size() ) ];
}

// Shifted by dx; skipStave leaves out a stroke that is the bare stave.
void DrawRune( Builder& b, const Rune& rune, float dx, bool skipStave )
{
	for( const std::vector< float >& stroke : rune.strokes )
	{
		if( skipStave && stroke.size() == 4 && stroke[ 0 ] == rune.staveX && stroke[ 2 ] == rune.staveX )
			continue;
		b.Polyline( stroke, dx );
	}
}

void Futhark( Builder& b, Rng& rng, float c )
{
	b.Place( 0.85f );
	DrawRune( b, RandomRune( rng ), 0.0f, false );
	b.Place();
	if( c > 0.4f )
		b.Ring( 0, 0, 1.0f );
	if( c > 0.75f )
	{
		b.Dot( -0.7f, 0, 0.05f );
		b.Dot( 0.7f, 0, 0.05f );
	}
}

// Several runes sharing one stave, some mirrored.
void Bindrune( Builder& b, Rng& rng, float c )
{
	std::vector< const Rune* > staved;
	for( const Rune& rune : Runes() )
		if( rune.staveX != NO_STAVE )
			staved.push_back( &rune );
	b.Place( 0.9f );
	b.Line( 0, -1, 0, 1 );
	int count = 2 + (int)( c * 2.99f );
	for( int i = 0; i < count; ++i )
	{
		const Rune& rune = *staved[ rng.Int( (int)staved.size() ) ];
		b.Place( 0.9f, 0.0f, 0.0f, 0.0f, rng.Chance( 0.5f ) );
		DrawRune( b, rune, -rune.staveX, true );
	}
}

// A band of small runes between two rings, one large rune in the middle.
void RuneCircle( Builder& b, Rng& rng, float c )
{
	b.Place();
	b.Ring( 0, 0, 0.97f );
	if( c > 0.3f )
		b.Ring( 0, 0, 0.68f );
	int count   = 6 + (int)( c * 8.99f );
	float start = rng.Range( 0.0f, TAU );
	for( int i = 0; i < count; ++i )
	{
		float a = start + TAU * (float)i / (float)count;
		b.Place( 0.1f, a - PI / 2.0f, 0.83f * std::cos( a ), 0.83f * std::sin( a ) );
		DrawRune( b, RandomRune( rng ), 0.0f, false );
		if( c > 0.6f )
		{
			float m = a + PI / (float)count;
			b.Place();
			b.Dot( 0.83f * std::cos( m ), 0.83f * std::sin( m ), 0.018f );
		}
	}
	b.Place( 0.42f );
	DrawRune( b, RandomRune( rng ), 0.0f, false );
}

// Arms from the centre, each ending in an ornament, in the manner of Icelandic magical staves.
void Stave( Builder& b, Rng& rng, float c )
{
	int arms      = 3 + (int)( c * 5.99f );
	float turn    = rng.Chance( 0.6f ) ? PI / 2.0f : rng.Range( 0.0f, TAU );
	int period    = arms % 2 == 0 && rng.Chance( 0.5f ) ? 2 : 1;// alternate two ornaments
	int ornament[ 2 ] = { rng.Int( 8 ), rng.Int( 8 ) };
	bool bar[ 2 ]     = { c > 0.5f && rng.Chance( 0.5f ), c > 0.5f && rng.Chance( 0.5f ) };
	float inner       = rng.Chance( 0.5f ) ? 0.14f : 0.0f;
	const float L     = 0.75f;

	b.Place();
	if( inner > 0.0f )
		b.Ring( 0, 0, inner );
	else if( rng.Chance( 0.5f ) )
		b.Dot( 0, 0, 0.05f );
	for( int i = 0; i < arms; ++i )
	{
		int p = i % period;
		// Each arm along +x of its own frame.
		b.Place( 1.0f, turn + TAU * (float)i / (float)arms );
		b.Line( inner, 0, L, 0 );
		if( bar[ p ] )
			b.Line( 0.45f, -0.09f, 0.45f, 0.09f );
		switch( ornament[ p ] )
		{
		case 0:// arrow
			b.Line( L, 0, L - 0.15f, 0.13f );
			b.Line( L, 0, L - 0.15f, -0.13f );
			break;
		case 1:// fork
			b.Line( L, 0, L + 0.15f, 0.14f );
			b.Line( L, 0, L + 0.15f, -0.14f );
			break;
		case 2:// circle
			b.Ring( L + 0.1f, 0, 0.1f );
			break;
		case 3:// one or two crossbars
			b.Line( L, -0.15f, L, 0.15f );
			if( c > 0.3f )
				b.Line( L - 0.12f, -0.1f, L - 0.12f, 0.1f );
			break;
		case 4:// trident
			b.Line( L, -0.13f, L, 0.13f );
			b.Line( L, 0.13f, L + 0.15f, 0.13f );
			b.Line( L, 0, L + 0.17f, 0 );
			b.Line( L, -0.13f, L + 0.15f, -0.13f );
			break;
		case 5:// hook
			b.Arc( L, 0.1f, 0.1f, -PI / 2.0f, PI / 2.0f );
			break;
		case 6:// dot
			b.Dot( L + 0.06f, 0, 0.06f );
			break;
		default:// branches halfway, crossbar at the end
			b.Line( L * 0.55f, 0, L * 0.55f + 0.15f, 0.15f );
			b.Line( L * 0.55f, 0, L * 0.55f + 0.15f, -0.15f );
			b.Line( L, -0.12f, L, 0.12f );
			break;
		}
	}
}

// A stem with groups of notches.
void Ogham( Builder& b, Rng& rng, float c )
{
	b.Place();
	b.Line( 0, -0.95f, 0, 0.95f );
	int groups       = 3 + (int)( c * 4.99f );
	const float step = 0.075f;
	float y          = -0.85f;
	for( int g = 0; g < groups; ++g )
	{
		int kind  = rng.Int( 4 );
		int count = 1 + rng.Int( 5 );
		if( y + count * step > 0.9f )
			break;
		for( int j = 0; j < count; ++j )
		{
			float yy = y + ( (float)j + 0.5f ) * step;
			switch( kind )
			{
			case 0: b.Line( 0, yy, -0.32f, yy ); break;
			case 1: b.Line( 0, yy, 0.32f, yy ); break;
			case 2: b.Line( -0.32f, yy - 0.07f, 0.32f, yy + 0.07f ); break;
			default: b.Line( -0.1f, yy, 0.1f, yy ); break;
			}
		}
		y += count * step + 0.12f;
	}
}

// Printed circuit traces on a grid, with 45 degree bends, from a pad to a via.
// With a shape, only the cells well inside it are used, and the grid follows its thickness.
void Circuit( Builder& b, Rng& rng, float c, float bx, float by, const Field* f )
{
	b.Place();
	float cell = 2.0f / ( 5.0f + c * 7.0f ) * ( f ? Thickness( *f ) : 1.0f );
	if( cell <= 0.0f )
		return;
	cell       = std::max( cell, std::sqrt( 4.0f * bx * by / 6000.0f ) );
	int cols   = std::max( 2, (int)( 2.0f * bx / cell ) );
	int rows   = std::max( 2, (int)( 2.0f * by / cell ) );
	float sx   = 2.0f * bx / (float)cols;
	float sy   = 2.0f * by / (float)rows;
	float pad  = 0.3f * std::min( sx, sy );
	auto X     = [ & ]( int i ) { return -bx + ( (float)i + 0.5f ) * sx; };
	auto Y     = [ & ]( int j ) { return -by + ( (float)j + 0.5f ) * sy; };
	std::vector< char > used( (size_t)( cols * rows ), 0 );
	int freeCells = cols * rows;
	if( f )
		for( int j = 0; j < rows; ++j )
			for( int i = 0; i < cols; ++i )
				if( f->At( X( i ), Y( j ) ) < 0.45f * std::min( sx, sy ) )
				{
					used[ j * cols + i ] = 1;
					--freeCells;
				}
	const int DX[ 8 ] = { 1, 1, 0, -1, -1, -1, 0, 1 };
	const int DY[ 8 ] = { 0, 1, 1, 1, 0, -1, -1, -1 };

	int traces = f ? std::max( 1, (int)( (float)freeCells * ( 0.06f + 0.12f * c ) ) ) : 3 + (int)( c * 12.0f );
	for( int t = 0; t < traces; ++t )
	{
		// The n-th free cell, n at random.
		if( freeCells <= 0 )
			break;
		int n = rng.Int( freeCells ), x = -1, y = -1;
		for( int k = 0; k < cols * rows && x < 0; ++k )
			if( !used[ k ] && n-- == 0 )
			{
				x = k % cols;
				y = k / cols;
			}
		used[ y * cols + x ] = 1;
		--freeCells;
		std::vector< int > corners = { x, y };
		int dir  = rng.Int( 4 ) * 2;// starts straight
		int legs = 1 + rng.Int( 3 );
		for( int leg = 0; leg < legs; ++leg )
		{
			int length = 1 + rng.Int( 4 );
			bool moved = false;
			for( int s = 0; s < length; ++s )
			{
				int nx = x + DX[ dir ], ny = y + DY[ dir ];
				if( nx < 0 || ny < 0 || nx >= cols || ny >= rows || used[ ny * cols + nx ] )
					break;
				x = nx;
				y = ny;
				used[ y * cols + x ] = 1;
				--freeCells;
				moved = true;
			}
			if( moved )
				corners.insert( corners.end(), { x, y } );
			dir = ( dir + ( rng.Chance( 0.5f ) ? 1 : 7 ) ) % 8;
		}
		if( corners.size() < 4 )
		{
			b.Dot( X( x ), Y( y ), pad * 0.6f );
			continue;
		}
		b.Dot( X( corners[ 0 ] ), Y( corners[ 1 ] ), pad * 0.55f );
		for( size_t k = 2; k + 1 < corners.size(); k += 2 )
			b.Line( X( corners[ k - 2 ] ), Y( corners[ k - 1 ] ), X( corners[ k ] ), Y( corners[ k + 1 ] ) );
		b.Ring( X( x ), Y( y ), pad );
	}
}

// An integrated circuit: its body, and traces fanning out from its pins. With a shape, the chip is
// drawn at centre, scaled by size, and its traces stop where the shape ends.
void Chip( Builder& b, Rng& rng, float c, float bx, float by, const Field* f = nullptr, Vec centre = { 0.0f, 0.0f }, float size = 1.0f )
{
	b.Place();
	b.SetBase( centre.x, centre.y, size );
	// Depth of a local point inside the shape, in local units.
	auto Depth = [ & ]( float x, float y ) { return f ? f->At( centre.x + x * size, centre.y + y * size ) / size : 1.0f; };
	float margin = f ? std::max( f->step * 0.5f / size, 0.04f ) : 0.0f;
	float hw = 0.38f * bx, hh = 0.38f * by;
	b.Polyline( { -hw, -hh, hw, -hh, hw, hh, -hw, hh }, 0.0f, true );
	b.Arc( 0, hh, 0.07f, PI, TAU );
	b.Dot( -hw + 0.09f, hh - 0.09f, 0.03f );

	int pins = 2 + (int)( c * 3.99f );
	for( int side = 0; side < 4; ++side )
	{
		// Outward normal n and tangent t of this side.
		float nx = side == 0 ? 1.0f : side == 2 ? -1.0f : 0.0f;
		float ny = side == 1 ? 1.0f : side == 3 ? -1.0f : 0.0f;
		float tx = -ny, ty = nx;
		float halfN  = nx != 0.0f ? hw : hh;
		float halfT  = nx != 0.0f ? hh : hw;
		float boxN   = nx != 0.0f ? bx : by;
		float boxT   = nx != 0.0f ? by : bx;
		float run    = rng.Range( 0.02f, 0.1f );
		float fan    = rng.Range( 0.3f, 1.0f );
		auto Line = [ & ]( float u0, float v0, float u1, float v1 ) {
			b.Line( nx * u0 + tx * v0, ny * u0 + ty * v0, nx * u1 + tx * v1, ny * u1 + ty * v1 );
		};
		for( int p = 0; p < pins; ++p )
		{
			float v  = halfT * ( -0.8f + 1.6f * ( (float)p + 0.5f ) / (float)pins );
			float u1 = halfN + 0.07f;
			Line( halfN, v, u1, v );
			if( rng.Chance( 0.2f ) )
			{
				b.Dot( nx * u1 + tx * v, ny * u1 + ty * v, 0.025f );
				continue;
			}
			// Pins further from the middle bend further out: the traces never cross.
			float dv   = v / halfT * fan * ( boxT - halfT ) * 0.8f;
			float u2   = u1 + run;
			float room = std::max( 0.0f, boxN * 0.9f - u2 );
			if( std::abs( dv ) > room )
				dv = dv > 0.0f ? room : -room;
			float u3   = u2 + std::abs( dv );
			float uEnd = std::max( u3 + 0.05f, boxN * rng.Range( 0.75f, 0.95f ) );
			auto Inside = [ & ]( float u, float w ) { return Depth( nx * u + tx * w, ny * u + ty * w ) > margin; };
			if( f )
			{
				if( !Inside( u2, v ) || !Inside( u3, v + dv ) )
				{
					b.Dot( nx * u1 + tx * v, ny * u1 + ty * v, 0.025f );
					continue;
				}
				// As far out as the shape goes, up to four times the room of the box.
				float stepU = std::max( f->step * 0.5f / size, 0.01f );
				uEnd        = u3;
				while( uEnd < 4.0f * boxN && Inside( uEnd + stepU, v + dv ) )
					uEnd += stepU;
				uEnd = u3 + ( uEnd - u3 ) * rng.Range( 0.6f, 1.0f );
			}
			Line( u1, v, u2, v );
			Line( u2, v, u3, v + dv );
			Line( u3, v + dv, uEnd, v + dv );
			b.Ring( nx * uEnd + tx * ( v + dv ), ny * uEnd + ty * ( v + dv ), 0.035f );
		}
	}
	b.SetBase();
}

// A star polygon in a circle, with occult-diagram ornaments.
void Sigil( Builder& b, Rng& rng, float c )
{
	b.Place();
	const float R = 0.92f;
	b.Ring( 0, 0, R );
	int n = 5 + rng.Int( 5 );
	int k = 1 + rng.Int( std::max( 1, ( n - 1 ) / 2 ) );
	auto Point = [ & ]( int i ) {
		float a = PI / 2.0f + TAU * (float)i / (float)n;
		return Vec{ R * std::cos( a ), R * std::sin( a ) };
	};
	for( int i = 0; i < n; ++i )
	{
		Vec p = Point( i ), q = Point( i + k );
		b.Line( p.x, p.y, q.x, q.y );
	}

	int order[ 6 ] = { 0, 1, 2, 3, 4, 5 };
	for( int i = 5; i > 0; --i )
		std::swap( order[ i ], order[ rng.Int( i + 1 ) ] );
	int extras = 1 + (int)( c * 3.99f );
	for( int e = 0; e < extras; ++e )
	{
		switch( order[ e ] )
		{
		case 0:// circle inside the star
			b.Ring( 0, 0, R * std::cos( PI * (float)k / (float)n ) );
			break;
		case 1:// small circles on the vertices
			for( int i = 0; i < n; ++i )
				b.Ring( Point( i ).x, Point( i ).y, 0.07f );
			break;
		case 2:// spokes
			for( int i = 0; i < n; ++i )
				b.Line( 0, 0, Point( i ).x, Point( i ).y );
			break;
		case 3:// crescent
			b.Arc( 0, 0, 0.28f, PI * 0.3f, PI * 1.7f );
			b.Arc( 0.1f, 0, 0.22f, PI * 0.35f, PI * 1.65f );
			break;
		case 4:// triangle
			b.Polyline( { 0, 0.35f, 0.3f, -0.18f, -0.3f, -0.18f }, 0.0f, true );
			break;
		default:// second outer ring
			b.Ring( 0, 0, R + 0.06f );
			break;
		}
	}
	if( rng.Chance( 0.5f ) )
		b.Dot( 0, 0, 0.05f );
}

// Stars joined by their minimum spanning tree.
// With a shape, stars only inside it, as many as its area holds.
void Constellation( Builder& b, Rng& rng, float c, float bx, float by, const Field* f )
{
	b.Place();
	float unit   = f ? Thickness( *f ) : 1.0f;// sizes and spacing follow the shape's thickness
	float fill   = f && unit > 0.0f ? std::min( std::max( Area( *f ) / ( PI * unit * unit ), 1.0f ), 25.0f ) : 1.0f;
	size_t count = (size_t)( ( 5.0f + c * 10.0f ) * fill );
	std::vector< Vec > stars;
	for( size_t attempt = 0; attempt < 80 * count && stars.size() < count; ++attempt )
	{
		Vec p     = { rng.Range( -bx, bx ) * 0.9f, rng.Range( -by, by ) * 0.9f };
		bool free = !f || f->At( p.x, p.y ) > 0.08f * unit;
		for( size_t s = 0; free && s < stars.size(); ++s )
			free = std::hypot( stars[ s ].x - p.x, stars[ s ].y - p.y ) > 0.22f * unit;
		if( free )
			stars.push_back( p );
	}
	size_t n = stars.size();
	if( n == 0 )
		return;
	auto Star = [ & ]( const Vec& p ) { b.Dot( p.x, p.y, rng.Range( 0.02f, 0.055f ) * unit ); };
	std::vector< bool > linked( n, false );
	std::vector< float > nearest( n, 1e30f );
	std::vector< size_t > parent( n, 0 );
	Star( stars[ 0 ] );
	linked[ 0 ] = true;
	for( size_t i = 1; i < n; ++i )
		nearest[ i ] = std::hypot( stars[ i ].x - stars[ 0 ].x, stars[ i ].y - stars[ 0 ].y );
	for( size_t added = 1; added < n; ++added )
	{
		size_t j = 0;
		float best = 1e30f;
		for( size_t i = 0; i < n; ++i )
			if( !linked[ i ] && nearest[ i ] < best )
			{
				best = nearest[ i ];
				j    = i;
			}
		linked[ j ] = true;
		b.Line( stars[ parent[ j ] ].x, stars[ parent[ j ] ].y, stars[ j ].x, stars[ j ].y );
		Star( stars[ j ] );
		for( size_t i = 0; i < n; ++i )
		{
			float d = std::hypot( stars[ i ].x - stars[ j ].x, stars[ i ].y - stars[ j ].y );
			if( !linked[ i ] && d < nearest[ i ] )
			{
				nearest[ i ] = d;
				parent[ i ]  = j;
			}
		}
	}
}

// The passages of a random maze, drawn in the order it is dug.
// With a shape, only its cells, one maze per separate part of it.
void Maze( Builder& b, Rng& rng, float c, float bx, float by, const Field* f )
{
	b.Place();
	float density = ( 3.0f + c * 5.0f ) / ( f ? std::max( Thickness( *f ), 1e-3f ) : 1.0f );
	int cols      = std::max( 2, (int)std::round( density * bx ) );
	int rows      = std::max( 2, (int)std::round( density * by ) );
	int most      = f ? 1500 : 60;
	while( cols * rows > most )
		( cols >= rows ? cols : rows )--;
	float sx = 2.0f * bx / (float)cols;
	float sy = 2.0f * by / (float)rows;
	auto X   = [ & ]( int cell ) { return -bx + ( (float)( cell % cols ) + 0.5f ) * sx; };
	auto Y   = [ & ]( int cell ) { return -by + ( (float)( cell / cols ) + 0.5f ) * sy; };
	const int DX[ 4 ] = { 1, 0, -1, 0 };
	const int DY[ 4 ] = { 0, 1, 0, -1 };

	// Cells outside the shape count as visited from the start.
	std::vector< char > visited( (size_t)( cols * rows ), 0 );
	std::vector< int > starts;
	for( int k = 0; k < cols * rows; ++k )
	{
		if( f && f->At( X( k ), Y( k ) ) < 0.3f * std::min( sx, sy ) )
			visited[ k ] = 1;
		else
			starts.push_back( k );
	}
	if( starts.empty() )
		return;
	// From a random cell first, then from the first cell of each part not reached yet.
	std::swap( starts[ 0 ], starts[ rng.Int( (int)starts.size() ) ] );
	for( int start : starts )
	{
		if( visited[ start ] )
			continue;
		std::vector< int > stack = { start };
		visited[ start ] = 1;
		b.Ring( X( start ), Y( start ), 0.25f * std::min( sx, sy ) );
		int lastDir   = -1;
		bool advanced = false;
		while( !stack.empty() )
		{
			int cell = stack.back();
			int x = cell % cols, y = cell / cols;
			int options[ 4 ], count = 0;
			for( int d = 0; d < 4; ++d )
			{
				int nx = x + DX[ d ], ny = y + DY[ d ];
				if( nx >= 0 && ny >= 0 && nx < cols && ny < rows && !visited[ ny * cols + nx ] )
					options[ count++ ] = d;
			}
			if( count == 0 )
			{
				if( advanced )// dead end
					b.Dot( X( cell ), Y( cell ), 0.12f * std::min( sx, sy ) );
				stack.pop_back();
				advanced = false;
				lastDir  = -1;
				continue;
			}
			int d    = options[ rng.Int( count ) ];
			int next = ( y + DY[ d ] ) * cols + x + DX[ d ];
			visited[ next ] = 1;
			if( d == lastDir )// straight on: lengthen the last line
			{
				b.prims.back().bx = X( next );
				b.prims.back().by = Y( next );
			}
			else
				b.Line( X( cell ), Y( cell ), X( next ), Y( next ) );
			lastDir  = d;
			advanced = true;
			stack.push_back( next );
		}
	}
}

// Concentric rings of a head-up display: arcs, ticks, dashes, and a crosshair.
void Hud( Builder& b, Rng& rng, float c )
{
	b.Place();
	int rings = 2 + (int)( c * 3.0f );
	float r   = 0.95f;
	for( int i = 0; i < rings && r > 0.2f; ++i )
	{
		switch( rng.Int( 5 ) )
		{
		case 0:
			b.Ring( 0, 0, r );
			break;
		case 1:
		{
			int m   = 1 + rng.Int( 3 );
			float a = rng.Range( 0.0f, TAU );
			for( int j = 0; j < m; ++j, a += TAU / (float)m )
				b.Arc( 0, 0, r, a, a + rng.Range( 0.4f, TAU / (float)m - 0.3f ) );
			break;
		}
		case 2:
		{
			int m = 12 + 4 * rng.Int( 4 );
			for( int j = 0; j < m; ++j )
			{
				float a     = TAU * (float)j / (float)m;
				float inner = j % 4 == 0 ? r - 0.1f : r - 0.05f;
				b.Line( inner * std::cos( a ), inner * std::sin( a ), r * std::cos( a ), r * std::sin( a ) );
			}
			break;
		}
		case 3:
		{
			int m      = 8 + rng.Int( 9 );
			float step = TAU / (float)m;
			for( int j = 0; j < m; ++j )
				b.Arc( 0, 0, r, step * (float)j, step * ( (float)j + 0.5f ) );
			break;
		}
		default:
		{
			b.Ring( 0, 0, r );
			int m = 3 + rng.Int( 2 );
			for( int j = 0; j < m; ++j )
			{
				float a = rng.Range( 0.0f, TAU );
				b.Dot( r * std::cos( a ), r * std::sin( a ), 0.03f );
			}
			break;
		}
		}
		r -= rng.Range( 0.14f, 0.22f );
	}
	b.Line( -0.12f, 0, -0.04f, 0 );
	b.Line( 0.04f, 0, 0.12f, 0 );
	b.Line( 0, -0.12f, 0, -0.04f );
	b.Line( 0, 0.04f, 0, 0.12f );
	b.Dot( 0, 0, 0.025f );
}

// ---- Styles that follow a shape ----

// Symbols in the largest free circles of the shape, biggest first, until they get too small.
void Pack( Builder& b, Rng& rng, float c, const Field& f, void ( *symbol )( Builder&, Rng&, float ) )
{
	std::vector< Circle > taken;
	int count   = 1 + (int)( c * 15.0f );
	float first = 0.0f;
	for( int i = 0; i < count && b.prims.size() < 3000; ++i )
	{
		Circle circle = Largest( f, taken );
		if( i == 0 )
			first = circle.radius;
		if( circle.radius <= 0.0f || circle.radius < first * 0.2f || circle.radius < 1.5f * f.step )
			break;
		b.SetBase( circle.centre.x, circle.centre.y, circle.radius * f.size );
		symbol( b, rng, c );
		taken.push_back( circle );
	}
	b.SetBase();
}

void PackChips( Builder& b, Rng& rng, float c, const Field& f )
{
	std::vector< Circle > taken;
	int count   = 1 + (int)( c * 4.0f );
	float first = 0.0f;
	for( int i = 0; i < count; ++i )
	{
		Circle circle = Largest( f, taken );
		if( i == 0 )
			first = circle.radius;
		if( circle.radius <= 0.0f || circle.radius < first * 0.35f || circle.radius < 3.0f * f.step )
			break;
		// A body about half the circle; its traces run on to the edges of the shape.
		Chip( b, rng, c, 1.2f, 1.2f, &f, circle.centre, circle.radius * f.size );
		taken.push_back( circle );
	}
}

// Edge of the shape, then a band of runes along it, then a rune in what is left in the middle.
void RuneBand( Builder& b, Rng& rng, float c, const Field& f )
{
	Circle deepest = Largest( f, {} );
	if( deepest.radius <= 0.0f )
		return;
	float edge  = std::max( 0.05f * deepest.radius, f.step );
	float band  = 0.32f * deepest.radius * f.size;
	float rune  = band * 0.36f;// half height of a rune
	b.Place();
	for( const std::vector< Vec >& line : Contours( f, edge ) )
		b.Path( line );
	if( c > 0.3f )
		for( const std::vector< Vec >& line : Contours( f, edge + band ) )
			b.Path( line );
	// Spread wider when the whole band would hold too many runes.
	std::vector< std::vector< Vec > > middles = Contours( f, edge + band * 0.5f );
	float total = 0.0f;
	for( const std::vector< Vec >& line : middles )
		total += Length( line );
	float spacing = std::max( rune * 1.5f, total / ( 60.0f + c * 200.0f ) );
	for( const std::vector< Vec >& line : middles )
	{
		float length = Length( line );
		int count    = (int)( length / spacing );
		for( int k = 0; k < count; ++k )
		{
			Vec direction;
			Vec p   = PointAlong( line, ( (float)k + 0.5f ) * length / (float)count, &direction );
			Vec out = Outward( f, p );
			// Upright towards the outside of the shape.
			b.Place( rune, std::atan2( out.y, out.x ) - PI / 2.0f, p.x, p.y );
			DrawRune( b, RandomRune( rng ), 0.0f, false );
			if( c > 0.6f )
			{
				Vec m = PointAlong( line, ( (float)k + 1.0f ) * length / (float)count );
				b.Place();
				b.Dot( m.x, m.y, rune * 0.15f );
			}
		}
	}
	float inner = deepest.radius - edge - band;
	if( inner > 2.0f * f.step )
	{
		b.SetBase( deepest.centre.x, deepest.centre.y, inner * 0.85f );
		Bindrune( b, rng, c * 0.5f );
		b.SetBase();
	}
	b.Place();
}

// Points spread along the inset outline, joined as a star, with ornaments.
void SigilShape( Builder& b, Rng& rng, float c, const Field& f )
{
	Circle deepest = Largest( f, {} );
	if( deepest.radius <= 0.0f )
		return;
	float R     = deepest.radius;
	float level = std::max( 0.08f * R, f.step );
	b.Place();
	std::vector< std::vector< Vec > > lines = Contours( f, level );
	if( lines.empty() )
		return;
	float total = 0.0f;
	for( const std::vector< Vec >& line : lines )
	{
		b.Path( line );
		total += Length( line );
	}
	// Points along each outline, in proportion to its length; each outline makes its own star,
	// whose chords are kept only where they stay inside the shape.
	int perimeterPoints = 5 + rng.Int( 5 ) + (int)( c * 6.0f );
	int k               = 1 + rng.Int( 3 );
	std::vector< Vec > points;
	for( const std::vector< Vec >& line : lines )
	{
		float length = Length( line );
		int n        = std::max( 3, (int)std::round( (float)perimeterPoints * length / ( total / std::sqrt( (float)lines.size() ) ) ) );
		n            = std::min( n, 60 );
		float start  = rng.Range( 0.0f, length );
		size_t first = points.size();
		for( int i = 0; i < n; ++i )
			points.push_back( PointAlong( line, std::fmod( start + length * (float)i / (float)n, length ) ) );
		int step = std::min( k, std::max( 1, ( n - 1 ) / 2 ) );
		for( int i = 0; i < n; ++i )
		{
			Vec p = points[ first + i ], q = points[ first + ( i + step ) % n ];
			int samples = (int)std::ceil( std::hypot( q.x - p.x, q.y - p.y ) / ( f.step * 0.5f ) );
			bool inside = true;
			for( int s = 1; s < samples && inside; ++s )
			{
				float t = (float)s / (float)samples;
				inside  = f.At( p.x + ( q.x - p.x ) * t, p.y + ( q.y - p.y ) * t ) > 0.0f;
			}
			if( inside )
				b.Line( p.x, p.y, q.x, q.y );
		}
	}

	int order[ 5 ] = { 0, 1, 2, 3, 4 };
	for( int i = 4; i > 0; --i )
		std::swap( order[ i ], order[ rng.Int( i + 1 ) ] );
	int extras = 1 + (int)( c * 2.99f );
	for( int e = 0; e < extras; ++e )
	{
		switch( order[ e ] )
		{
		case 0:// inner outline
			for( const std::vector< Vec >& line : Contours( f, 0.5f * R ) )
				b.Path( line );
			break;
		case 1:// small circles on the points
			for( const Vec& p : points )
				b.Ring( p.x, p.y, 0.06f * R );
			break;
		case 2:// spokes from the deepest point
			for( const Vec& p : points )
				b.Line( deepest.centre.x, deepest.centre.y, p.x, p.y );
			break;
		case 3:// crescent in the middle
			b.Arc( deepest.centre.x, deepest.centre.y, 0.28f * R, PI * 0.3f, PI * 1.7f );
			b.Arc( deepest.centre.x + 0.1f * R, deepest.centre.y, 0.22f * R, PI * 0.35f, PI * 1.65f );
			break;
		default:// second outline just inside the edge
			for( const std::vector< Vec >& line : Contours( f, level * 0.4f ) )
				b.Path( line );
			break;
		}
	}
}

// Outlines of the shape inset step by step: plain, dashed, graduated or dotted; a crosshair in the middle.
void HudShape( Builder& b, Rng& rng, float c, const Field& f )
{
	Circle deepest = Largest( f, {} );
	if( deepest.radius <= 0.0f )
		return;
	float R     = deepest.radius;
	float level = std::max( 0.05f * R, f.step );
	int rings   = 2 + (int)( c * 3.0f );
	b.Place();
	for( int i = 0; i < rings && level < 0.85f * R; ++i )
	{
		int kind = rng.Int( 4 );
		for( const std::vector< Vec >& line : Contours( f, level ) )
		{
			float length = Length( line );
			switch( kind )
			{
			case 0:
				b.Path( line );
				break;
			case 1:
			{
				float dash = rng.Range( 0.08f, 0.2f ) * R;
				for( float s = 0.0f; s + dash * 0.5f < length; s += dash * 2.0f )
					b.Path( Piece( line, s, std::min( s + dash, length ) ) );
				break;
			}
			case 2:
			{
				b.Path( line );
				float spacing = 0.08f * R;
				int ticks     = std::min( (int)( length / spacing ), 200 );
				for( int t = 0; t < ticks; ++t )
				{
					Vec p   = PointAlong( line, (float)t * spacing );
					Vec out = Outward( f, p );
					float l = ( t % 4 == 0 ? 0.08f : 0.04f ) * R;
					b.Line( p.x, p.y, p.x - out.x * l, p.y - out.y * l );
				}
				break;
			}
			default:
			{
				b.Path( line );
				int dots = 2 + rng.Int( 3 );
				for( int t = 0; t < dots; ++t )
				{
					Vec p = PointAlong( line, rng.Range( 0.0f, length ) );
					b.Dot( p.x, p.y, 0.025f * R );
				}
				break;
			}
			}
		}
		level += rng.Range( 0.12f, 0.2f ) * R;
	}
	b.SetBase( deepest.centre.x, deepest.centre.y, R );
	b.Line( -0.12f, 0, -0.04f, 0 );
	b.Line( 0.04f, 0, 0.12f, 0 );
	b.Line( 0, -0.12f, 0, -0.04f );
	b.Line( 0, 0.04f, 0, 0.12f );
	b.Dot( 0, 0, 0.025f );
	b.SetBase();
}

// ---- More symbols ----

Vec Polar( float r, float a )
{
	return { r * std::cos( a ), r * std::sin( a ) };
}

int Gcd( int a, int b )
{
	while( b != 0 )
	{
		int t = a % b;
		a     = b;
		b     = t;
	}
	return a;
}

void SortFrom( std::vector< Vec >& points, Vec origin )
{
	std::stable_sort( points.begin(), points.end(), [ & ]( const Vec& p, const Vec& q ) {
		return std::hypot( p.x - origin.x, p.y - origin.y ) < std::hypot( q.x - origin.x, q.y - origin.y );
	} );
}

// An alchemical sign: a body (circle, triangle, square, crescent), a mark inside it, horns, a cross or a
// small circle above it, a cross or an arrow below it; with complexity, a frame and a ring of small marks.
void Alchemy( Builder& b, Rng& rng, float c )
{
	bool framed  = c > 0.45f;
	int body     = rng.Int( 5 );// circle, triangle up, triangle down, square, crescent
	int above    = rng.Int( 4 );// nothing, horns, cross, small circle
	int below    = rng.Int( 4 );// nothing, cross, double cross, arrow
	int inner    = body == 4 ? 0 : rng.Int( 6 );// nothing, dot, bar, stem, cross, small circle
	float r      = above && below ? 0.3f : 0.4f;
	float cy     = above && below ? 0.0f : above ? -0.22f : below ? 0.22f : 0.0f;
	float top    = cy + ( body == 2 ? 0.5f * r : body == 3 ? 0.75f * r : r );
	float bottom = cy - ( body == 1 ? 0.5f * r : body == 3 ? 0.75f * r : r );
	float bar    = body == 0 ? r : body == 3 ? 0.75f * r : 0.8f * r;// half width of a bar across it
	b.Place( framed ? 0.72f : 1.0f );
	switch( body )
	{
	case 0: b.Ring( 0, cy, r ); break;
	case 1: b.Polyline( { 0, cy + r, 0.87f * r, cy - 0.5f * r, -0.87f * r, cy - 0.5f * r }, 0.0f, true ); break;
	case 2: b.Polyline( { 0, cy - r, -0.87f * r, cy + 0.5f * r, 0.87f * r, cy + 0.5f * r }, 0.0f, true ); break;
	case 3: b.Polyline( { -bar, cy - bar, bar, cy - bar, bar, cy + bar, -bar, cy + bar }, 0.0f, true ); break;
	default:
		b.Arc( 0, cy, r, PI * 0.25f, PI * 1.75f );
		b.Arc( 0.35f * r, cy, 0.75f * r, PI * 0.42f, PI * 1.58f );
		break;
	}
	if( inner == 1 )
		b.Dot( 0, cy, 0.07f );
	if( inner == 2 || inner == 4 )
		b.Line( -bar, cy, bar, cy );
	if( inner == 3 || inner == 4 )
		b.Line( 0, bottom, 0, top );
	if( inner == 5 )
		b.Ring( 0, cy, 0.3f * r );
	switch( above )
	{
	case 1: b.Arc( 0, top + 0.2f, 0.2f, PI * 1.05f, PI * 1.95f ); break;
	case 2:
		b.Line( 0, top, 0, top + 0.42f );
		b.Line( -0.14f, top + 0.27f, 0.14f, top + 0.27f );
		break;
	case 3: b.Ring( 0, top + 0.13f, 0.13f ); break;
	default: break;
	}
	switch( below )
	{
	case 1:
		b.Line( 0, bottom, 0, bottom - 0.5f );
		b.Line( -0.17f, bottom - 0.25f, 0.17f, bottom - 0.25f );
		break;
	case 2:
		b.Line( 0, bottom, 0, bottom - 0.5f );
		b.Line( -0.17f, bottom - 0.2f, 0.17f, bottom - 0.2f );
		b.Line( -0.12f, bottom - 0.38f, 0.12f, bottom - 0.38f );
		break;
	case 3:
		b.Line( 0, bottom, 0, bottom - 0.45f );
		b.Line( -0.12f, bottom - 0.33f, 0, bottom - 0.45f );
		b.Line( 0.12f, bottom - 0.33f, 0, bottom - 0.45f );
		break;
	default: break;
	}
	if( !framed )
		return;
	b.Place();
	b.Ring( 0, 0, 0.96f );
	if( c > 0.7f )
	{
		b.Ring( 0, 0, 0.7f );
		int marks = 4 + rng.Int( 5 );
		int kind  = rng.Int( 3 );
		for( int i = 0; i < marks; ++i )
		{
			float a = PI / 2.0f + TAU * (float)i / (float)marks;
			b.Place( 0.06f, a - PI / 2.0f, 0.83f * std::cos( a ), 0.83f * std::sin( a ) );
			if( kind == 0 )
				b.Dot( 0, 0, 0.6f );
			else if( kind == 1 )
				b.Polyline( { 0, 1, 0.87f, -0.5f, -0.87f, -0.5f }, 0.0f, true );
			else
			{
				b.Line( -1, 0, 1, 0 );
				b.Line( 0, -1, 0, 1 );
			}
		}
		b.Place();
	}
}

// An I Ching hexagram: six whole or broken lines, cast from the bottom up; with complexity, a frame and
// the marks of changing lines.
void Hexagram( Builder& b, Rng& rng, float c )
{
	bool framed = c > 0.4f;
	b.Place( framed ? 0.78f : 1.0f );
	for( int i = 0; i < 6; ++i )
	{
		float y   = -0.75f + 0.3f * (float)i;
		bool yang = rng.Chance( 0.5f );
		if( yang )
			b.Line( -0.65f, y, 0.65f, y );
		else
		{
			b.Line( -0.65f, y, -0.12f, y );
			b.Line( 0.12f, y, 0.65f, y );
		}
		if( c > 0.7f && rng.Chance( 0.25f ) )
		{
			if( yang )
				b.Ring( 0.82f, y, 0.06f );
			else
			{
				b.Line( 0.76f, y - 0.06f, 0.88f, y + 0.06f );
				b.Line( 0.76f, y + 0.06f, 0.88f, y - 0.06f );
			}
		}
	}
	if( framed )
	{
		b.Place();
		b.Ring( 0, 0, 0.97f );
	}
}

// Sacred geometry: seed or flower of life, Metatron's cube, star tetrahedron, or nested triangles in the
// manner of a yantra.
void Sacred( Builder& b, Rng& rng, float c )
{
	b.Place();
	switch( rng.Int( 4 ) )
	{
	case 0:
	{
		int layers = c > 0.5f ? 2 : 1;
		float r    = 0.9f / (float)( layers + 1 );
		std::vector< Vec > centres;
		for( int j = -layers; j <= layers; ++j )
			for( int i = -2 * layers; i <= 2 * layers; ++i )
			{
				Vec p = { ( (float)i + 0.5f * (float)j ) * r, (float)j * 0.866f * r };
				if( std::hypot( p.x, p.y ) < (float)layers * r * 1.01f )
					centres.push_back( p );
			}
		SortFrom( centres, { 0.0f, 0.0f } );
		for( const Vec& p : centres )
			b.Ring( p.x, p.y, r );
		if( c > 0.3f )
			b.Ring( 0, 0, 0.9f );
		if( c > 0.75f )
			b.Ring( 0, 0, 0.96f );
		break;
	}
	case 1:
	{
		const float r = 0.18f;
		std::vector< Vec > centres = { { 0.0f, 0.0f } };
		for( int ring = 1; ring <= 2; ++ring )
			for( int k = 0; k < 6; ++k )
				centres.push_back( Polar( 2.0f * r * (float)ring, PI / 2.0f + TAU * (float)k / 6.0f ) );
		for( const Vec& p : centres )
			b.Ring( p.x, p.y, r );
		if( c > 0.35f )
			for( size_t i = 0; i < centres.size(); ++i )
				for( size_t j = i + 1; j < centres.size(); ++j )
					b.Line( centres[ i ].x, centres[ i ].y, centres[ j ].x, centres[ j ].y );
		if( c > 0.7f )
			b.Ring( 0, 0, 0.96f );
		break;
	}
	case 2:
	{
		const float R = 0.9f;
		b.Ring( 0, 0, 0.96f );
		for( int t = 0; t < 2; ++t )
		{
			std::vector< float > points;
			for( int k = 0; k < 3; ++k )
			{
				Vec p = Polar( R, PI / 2.0f + PI * (float)t + TAU * (float)k / 3.0f );
				points.insert( points.end(), { p.x, p.y } );
			}
			b.Polyline( points, 0.0f, true );
		}
		if( c > 0.4f )
		{
			std::vector< float > hexagon;
			for( int k = 0; k < 6; ++k )
			{
				Vec p = Polar( R / 1.732f, TAU * (float)k / 6.0f );
				hexagon.insert( hexagon.end(), { p.x, p.y } );
			}
			b.Polyline( hexagon, 0.0f, true );
		}
		if( c > 0.6f )
			b.Ring( 0, 0, R * 0.5f );
		if( c > 0.8f )
			for( int t = 0; t < 2; ++t )
			{
				std::vector< float > points;
				for( int k = 0; k < 3; ++k )
				{
					Vec p = Polar( R * 0.5f, PI * (float)t + TAU * (float)k / 3.0f );
					points.insert( points.end(), { p.x, p.y } );
				}
				b.Polyline( points, 0.0f, true );
			}
		break;
	}
	default:
	{
		b.Ring( 0, 0, 0.96f );
		if( c > 0.5f )
		{
			b.Ring( 0, 0, 0.78f );
			for( int k = 0; k < 16; ++k )
			{
				float a = TAU * (float)k / 16.0f;
				Vec p   = Polar( 0.78f, a );
				b.Arc( p.x, p.y, 0.14f, a - PI / 2.0f, a + PI / 2.0f );
			}
		}
		int ups = 2 + (int)( c * 2.99f );
		for( int t = 0; t < 2 * ups + 1; ++t )
		{
			float apex = rng.Range( 0.15f, 0.68f ), base = -rng.Range( 0.1f, 0.6f );
			float half = std::sqrt( std::max( 0.49f - base * base, 0.01f ) );
			float sign = t % 2 == 0 ? -1.0f : 1.0f;// one more pointing down
			b.Polyline( { 0, sign * apex, half, sign * base, -half, sign * base }, 0.0f, true );
		}
		b.Dot( 0, 0, 0.03f );
		break;
	}
	}
}

// The flower of life laid over the shape: circles on a hexagonal lattice, from its deepest point out.
void SacredShape( Builder& b, float c, const Field& f )
{
	Circle deepest = Largest( f, {} );
	if( deepest.radius <= 0.0f )
		return;
	float r         = std::max( Thickness( f ) * ( 0.6f - 0.4f * c ), 2.0f * f.step );
	float x1        = f.x0 + (float)( f.cols - 1 ) * f.step, y1 = f.y0 + (float)( f.rows - 1 ) * f.step;
	float rowHeight = 0.866f * r;
	std::vector< Vec > centres;
	int j0 = (int)std::floor( ( f.y0 - deepest.centre.y ) / rowHeight ), j1 = (int)std::ceil( ( y1 - deepest.centre.y ) / rowHeight );
	for( int j = j0; j <= j1; ++j )
	{
		float shift = deepest.centre.x + 0.5f * (float)j * r;
		int i0 = (int)std::floor( ( f.x0 - shift ) / r ), i1 = (int)std::ceil( ( x1 - shift ) / r );
		for( int i = i0; i <= i1; ++i )
		{
			Vec p = { shift + (float)i * r, deepest.centre.y + (float)j * rowHeight };
			if( f.At( p.x, p.y ) > 0.0f )
				centres.push_back( p );
		}
	}
	SortFrom( centres, deepest.centre );
	if( centres.size() > 1200 )
		centres.resize( 1200 );
	b.Place();
	for( const Vec& p : centres )
		b.Ring( p.x, p.y, r );
	if( c > 0.3f )
		for( const std::vector< Vec >& line : Contours( f, std::max( 0.04f * deepest.radius, f.step ) ) )
			b.Path( line );
}

// Rings of motifs repeated around the centre: petals, scallops, spikes, dots, small circles, spokes.
void Mandala( Builder& b, Rng& rng, float c )
{
	b.Place();
	int n      = 6 + 2 * rng.Int( 6 );
	int layers = 2 + (int)( c * 3.99f );
	float half = PI / (float)n;
	float r    = 0.1f + 0.08f * rng.Uniform();
	if( rng.Chance( 0.5f ) )
		b.Dot( 0, 0, 0.035f );
	b.Ring( 0, 0, r );
	float dr = ( 0.95f - r ) / (float)layers;
	for( int l = 0; l < layers; ++l )
	{
		float r0 = r, r1 = r + dr, rc = 0.5f * ( r0 + r1 );
		float shift = l % 2 == 1 ? half : 0.0f;
		int kind    = rng.Int( 6 );
		for( int k = 0; k < n; ++k )
		{
			float a = shift + TAU * (float)k / (float)n;
			switch( kind )
			{
			case 0:// petal: out along one side, back along the other
			{
				std::vector< Vec > petal;
				for( int t = 0; t <= 12; ++t )
				{
					float u    = t <= 6 ? (float)t / 6.0f : (float)( 12 - t ) / 6.0f;
					float side = t <= 6 ? 1.0f : -1.0f;
					petal.push_back( Polar( r0 + ( r1 - r0 ) * u, a + side * 0.85f * half * std::sin( PI * u ) ) );
				}
				b.Path( petal );
				break;
			}
			case 1:// scallop
			{
				Vec p   = Polar( r0, a );
				float s = std::min( 0.9f * dr, r0 * std::sin( half ) );
				b.Arc( p.x, p.y, s, a - PI / 2.0f, a + PI / 2.0f );
				break;
			}
			case 2:// spike
			{
				Vec p = Polar( r0, a - half ), q = Polar( r1, a ), e = Polar( r0, a + half );
				b.Line( p.x, p.y, q.x, q.y );
				b.Line( q.x, q.y, e.x, e.y );
				break;
			}
			case 3:
			{
				Vec p = Polar( rc, a );
				b.Dot( p.x, p.y, std::min( 0.15f * dr, 0.3f * rc * std::sin( half ) ) );
				break;
			}
			case 4:
			{
				Vec p = Polar( rc, a );
				b.Ring( p.x, p.y, std::min( 0.4f * dr, 0.8f * rc * std::sin( half ) ) );
				break;
			}
			default:
			{
				Vec p = Polar( r0, a ), q = Polar( r1, a );
				b.Line( p.x, p.y, q.x, q.y );
				break;
			}
			}
		}
		if( kind != 0 || rng.Chance( 0.5f ) )
			b.Ring( 0, 0, r1 );
		r = r1;
	}
}

// Spirograph curves (hypotrochoid, epitrochoid), a rose or a Lissajous figure; with complexity, the same
// curve again with the pen closer in.
void Spiro( Builder& b, Rng& rng, float c )
{
	b.Place();
	int kind   = rng.Int( 4 );
	int curves = 1 + ( c > 0.5f ) + ( c > 0.85f );
	int q = 3 + rng.Int( 7 ), p = 1 + rng.Int( q - 1 );
	int g = Gcd( p, q );
	p /= g;
	q /= g;
	int la = 1 + rng.Int( 5 ), lb = 1 + rng.Int( 5 );
	g = Gcd( la, lb );
	la /= g;
	lb /= g;
	if( la == lb )
		++lb;
	float pen   = rng.Range( 0.4f, 1.0f );
	float phase = rng.Range( 0.0f, TAU );
	float ratio = (float)p / (float)q;// rolling circle radius, the fixed one being 1

	std::vector< std::vector< Vec > > lines;
	float most = 1e-6f;
	for( int k = 0; k < curves; ++k )
	{
		float d = pen * ( 1.0f - 0.3f * (float)k );
		float period;
		int samples;
		switch( kind )
		{
		case 0: case 1: period = TAU * (float)p; samples = std::min( 480, 100 + 80 * p ); break;
		case 2: period = PI * (float)p * ( ( p * q ) % 2 == 1 ? 1.0f : 2.0f ); samples = std::min( 480, 80 + 120 * p ); break;
		default: period = TAU; samples = std::min( 480, 80 + 40 * std::max( la, lb ) ); break;
		}
		std::vector< Vec > line;
		for( int s = 0; s <= samples; ++s )
		{
			float t = period * (float)s / (float)samples;
			Vec v;
			switch( kind )
			{
			case 0:
				v = { ( 1.0f - ratio ) * std::cos( t ) + d * ratio * std::cos( ( 1.0f - ratio ) / ratio * t ),
				      ( 1.0f - ratio ) * std::sin( t ) - d * ratio * std::sin( ( 1.0f - ratio ) / ratio * t ) };
				break;
			case 1:
				v = { ( 1.0f + ratio ) * std::cos( t ) - d * ratio * std::cos( ( 1.0f + ratio ) / ratio * t ),
				      ( 1.0f + ratio ) * std::sin( t ) - d * ratio * std::sin( ( 1.0f + ratio ) / ratio * t ) };
				break;
			case 2:
				v = Polar( std::cos( (float)q / (float)p * t ) * ( 0.4f + 0.6f * d ), t + (float)k * PI / (float)( 2 * q ) );
				break;
			default:
				v = { std::sin( (float)la * t + phase + 0.5f * (float)k ), std::sin( (float)lb * t ) * ( 1.0f - 0.2f * (float)k ) };
				break;
			}
			most = std::max( most, std::hypot( v.x, v.y ) );
			line.push_back( v );
		}
		lines.push_back( std::move( line ) );
	}
	float scale = 0.95f / most;
	for( std::vector< Vec >& line : lines )
	{
		for( Vec& v : line )
			v = { v.x * scale, v.y * scale };
		b.Path( line );
	}
}

// Rows `pitch` apart across the shape, along its longer side, from the first row on (`half` keeps them
// off the edges of the box): calls row( u0, u1, v ) for each stretch of a row, in frame coordinates (u along the row, v across it),
// which the builder turns a quarter when the shape is taller than wide. Without a shape, rows of the box.
template< typename Row >
void Rows( Builder& b, const Field* f, float bx, float by, float pitch, float half, Row row )
{
	bool turned = by > bx;
	float ux = turned ? by : bx, uy = turned ? bx : by;
	b.Place( 1.0f, turned ? -PI / 2.0f : 0.0f );// frame (u, v) is (v, -u) when turned
	for( float v = uy - pitch * 0.5f; v - half > -uy; v -= pitch )
	{
		if( !f )
		{
			row( -0.95f * ux, 0.95f * ux, v );
			continue;
		}
		float step  = f->step * 0.5f;
		float start = 0.0f;
		bool in     = false;
		for( float u = -ux;; u += step )
		{
			bool inside = u <= ux && ( turned ? f->At( v, -u ) : f->At( u, v ) ) > 0.0f;
			if( inside && !in )
			{
				start = u;
				in    = true;
			}
			else if( !inside && in )
			{
				row( start, u - step, v );
				in = false;
			}
			if( u > ux )
				break;
		}
	}
	b.Place();
}

// Lines of an invented script: a small alphabet of letters made of strokes on a 3 x 4 grid, written in
// words along rows, sometimes hung from a headline.
void Script( Builder& b, Rng& rng, float c, float bx, float by, const Field* f )
{
	float unit = f ? Thickness( *f ) : std::min( bx, by );
	if( unit <= 0.0f )
		return;
	float pitch = unit * ( 0.8f - 0.5f * c );
	if( f )
		pitch = std::max( pitch, 4.0f * f->step );
	float h = 0.55f * pitch, w = 0.6f * h;
	struct Mark
	{
		int type, a, b;
		float from, to;
	};
	std::vector< std::vector< Mark > > letters( (size_t)( 10 + rng.Int( 10 ) ) );
	for( std::vector< Mark >& letter : letters )
	{
		int strokes = 2 + rng.Int( 3 );
		for( int s = 0; s < strokes; ++s )
		{
			float kind = rng.Uniform();
			int a      = rng.Int( 12 );
			if( kind < 0.6f )
			{
				int e = rng.Int( 11 );
				letter.push_back( { LINE, a, e >= a ? e + 1 : e, 0.0f, 0.0f } );
			}
			else if( kind < 0.9f )
			{
				float from = (float)rng.Int( 4 ) * PI / 2.0f;
				letter.push_back( { ARC, a, 0, from, from + ( rng.Chance( 0.5f ) ? PI / 2.0f : PI ) } );
			}
			else
				letter.push_back( { DOT, a, 0, 0.0f, 0.0f } );
		}
	}
	bool headline = rng.Chance( 0.4f );
	auto Node     = [ & ]( int n, float x, float y ) { return Vec{ x + 0.5f * (float)( n % 3 ) * w, y + (float)( n / 3 ) / 3.0f * h }; };
	Rows( b, f, bx, by, pitch, 0.5f * h, [ & ]( float u0, float u1, float v ) {
		float base = v - 0.5f * h;
		float x    = u0;
		while( x + w <= u1 && b.prims.size() < 3500 )
		{
			int count   = 2 + rng.Int( 6 );
			float start = x;
			for( int k = 0; k < count && x + w <= u1; ++k, x += 1.4f * w )
				for( const Mark& m : letters[ (size_t)rng.Int( (int)letters.size() ) ] )
				{
					Vec p = Node( m.a, x, base );
					if( m.type == LINE )
					{
						Vec q = Node( m.b, x, base );
						b.Line( p.x, p.y, q.x, q.y );
					}
					else if( m.type == ARC )
						b.Arc( p.x, p.y, 0.5f * w, m.from, m.to );
					else
						b.Dot( p.x, p.y, 0.08f * w );
				}
			if( headline && x > start )
				b.Line( start - 0.1f * w, base + h, x - 0.3f * w, base + h );
			x += 1.2f * w;
		}
	} );
}

// Whole and broken bars, as in hexagrams, stacked across the shape.
void Bars( Builder& b, Rng& rng, float c, float bx, float by, const Field& f )
{
	float unit = Thickness( f );
	if( unit <= 0.0f )
		return;
	float pitch = std::max( unit * ( 0.6f - 0.35f * c ), 3.0f * f.step );
	float gap   = 0.5f * pitch;
	Rows( b, &f, bx, by, pitch, 0.25f * pitch, [ & ]( float u0, float u1, float v ) {
		u0 += 0.15f * pitch;
		u1 -= 0.15f * pitch;
		if( u1 <= u0 || b.prims.size() >= 3500 )
			return;
		if( rng.Chance( 0.5f ) )
			b.Line( u0, v, u1, v );
		else if( u1 - u0 < 6.0f * pitch )
		{
			float mid = 0.5f * ( u0 + u1 );
			b.Line( u0, v, mid - 0.5f * gap, v );
			b.Line( mid + 0.5f * gap, v, u1, v );
		}
		else
			for( float u = u0; u < u1; )
			{
				float end = std::min( u + rng.Range( 1.5f, 5.0f ) * pitch, u1 );
				b.Line( u, v, end, v );
				u = end + gap;
			}
	} );
}

// Centres of grid cells over the box, or over the shape where it is deeper than keep, sorted from a
// random point outwards; stagger shifts every other row by half a cell.
std::vector< Vec > GridCells( Rng& rng, float bx, float by, const Field* f, float spacingX, float spacingY, bool stagger, float keep )
{
	int cols = (int)( bx / spacingX ) + 2, rows = (int)( by / spacingY ) + 2;
	std::vector< Vec > cells;
	for( int j = -rows; j <= rows; ++j )
		for( int i = -cols; i <= cols; ++i )
		{
			Vec p = { ( (float)i + ( stagger && ( j & 1 ) ? 0.5f : 0.0f ) ) * spacingX, (float)j * spacingY };
			bool inside = f ? f->At( p.x, p.y ) > keep
			                : std::abs( p.x ) < bx - 0.5f * spacingX && std::abs( p.y ) < by - 0.5f * spacingY;
			if( inside )
				cells.push_back( p );
		}
	SortFrom( cells, { rng.Range( -bx, bx ), rng.Range( -by, by ) } );
	return cells;
}

// Truchet tiles: quarter circles or diagonals in each cell, turned at random, joining into curves.
void Truchet( Builder& b, Rng& rng, float c, float bx, float by, const Field* f )
{
	b.Place();
	float unit = f ? Thickness( *f ) : 1.0f;
	if( unit <= 0.0f )
		return;
	float area = f ? Area( *f ) : 4.0f * bx * by;
	float cell = std::max( unit * 2.0f / ( 4.0f + 8.0f * c ), std::sqrt( area / 1500.0f ) );
	if( f )
		cell = std::max( cell, 2.0f * f->step );
	bool arcs = rng.Chance( 0.65f );
	float h   = 0.5f * cell;
	for( const Vec& p : GridCells( rng, bx, by, f, cell, cell, false, -0.7f * cell ) )
	{
		bool flip = rng.Chance( 0.5f );
		if( arcs )
		{
			if( flip )
			{
				b.Arc( p.x + h, p.y - h, h, PI / 2.0f, PI );
				b.Arc( p.x - h, p.y + h, h, PI * 1.5f, TAU );
			}
			else
			{
				b.Arc( p.x - h, p.y - h, h, 0.0f, PI / 2.0f );
				b.Arc( p.x + h, p.y + h, h, PI, PI * 1.5f );
			}
		}
		else if( flip )
			b.Line( p.x - h, p.y - h, p.x + h, p.y + h );
		else
			b.Line( p.x - h, p.y + h, p.x + h, p.y - h );
	}
}

// A honeycomb of small hexagons, some with a dot, a smaller hexagon or the edges of a cube inside.
void Hex( Builder& b, Rng& rng, float c, float bx, float by, const Field* f )
{
	b.Place();
	float unit = f ? Thickness( *f ) : 1.0f;
	if( unit <= 0.0f )
		return;
	float area = f ? Area( *f ) : 4.0f * bx * by;
	float s    = std::max( unit * ( 0.5f - 0.32f * c ), std::sqrt( area / ( 2.6f * 450.0f ) ) );
	if( f )
		s = std::max( s, 1.5f * f->step );
	float chance = 0.15f + 0.35f * c;
	float r      = 0.86f * s;
	for( const Vec& p : GridCells( rng, bx, by, f, 1.732f * s, 1.5f * s, true, 0.3f * s ) )
	{
		std::vector< float > outline;
		for( int k = 0; k < 6; ++k )
		{
			Vec v = Polar( r, PI / 6.0f + TAU * (float)k / 6.0f );
			outline.insert( outline.end(), { p.x + v.x, p.y + v.y } );
		}
		b.Polyline( outline, 0.0f, true );
		if( !rng.Chance( chance ) )
			continue;
		switch( rng.Int( 3 ) )
		{
		case 0: b.Dot( p.x, p.y, 0.15f * s ); break;
		case 1:
		{
			std::vector< float > inner;
			for( size_t k = 0; k < outline.size(); k += 2 )
				inner.insert( inner.end(), { p.x + 0.45f * ( outline[ k ] - p.x ), p.y + 0.45f * ( outline[ k + 1 ] - p.y ) } );
			b.Polyline( inner, 0.0f, true );
			break;
		}
		default:// a cube seen from a corner
			for( int k = 0; k < 3; ++k )
			{
				Vec v = Polar( r, PI / 2.0f + TAU * (float)k / 3.0f );
				b.Line( p.x, p.y, p.x + v.x, p.y + v.y );
			}
			break;
		}
	}
}

// Branching discharges from a few roots, all growing at once, turning back where the shape ends.
void Lightning( Builder& b, Rng& rng, float c, float bx, float by, const Field* f )
{
	b.Place();
	float unit = f ? Thickness( *f ) : std::min( bx, by );
	if( unit <= 0.0f )
		return;
	auto Depth = [ & ]( Vec p ) { return f ? f->At( p.x, p.y ) : std::min( bx - std::abs( p.x ), by - std::abs( p.y ) ); };
	float stepLength = unit * ( 0.14f - 0.07f * c );
	if( f )
		stepLength = std::max( stepLength, 0.75f * f->step );
	float margin = f ? f->step : 0.02f;

	float area  = f ? Area( *f ) : 4.0f * bx * by;
	size_t most = (size_t)std::min( std::max( 0.5f * area / ( PI * unit * unit ), 1.0f ), 16.0f );
	std::vector< Vec > roots = { f ? Largest( *f, {} ).centre : Vec{ 0.0f, 0.0f } };
	for( int attempt = 0; attempt < 400 && roots.size() < most; ++attempt )
	{
		Vec p     = { rng.Range( -bx, bx ), rng.Range( -by, by ) };
		bool free = Depth( p ) > 0.3f * unit;
		for( const Vec& root : roots )
			free = free && std::hypot( root.x - p.x, root.y - p.y ) > 2.0f * unit;
		if( free )
			roots.push_back( p );
	}

	struct Tip
	{
		Vec p;
		float direction;
		int steps, generation;
	};
	std::deque< Tip > tips;
	int reach = std::max( 4, (int)( unit * ( 3.0f + 3.0f * c ) / stepLength ) );
	for( const Vec& root : roots )
	{
		b.Dot( root.x, root.y, 0.5f * stepLength );
		int arms    = 2 + rng.Int( 3 );
		float start = rng.Range( 0.0f, TAU );
		for( int a = 0; a < arms; ++a )
			tips.push_back( { root, start + TAU * (float)a / (float)arms + rng.Range( -0.3f, 0.3f ), reach, 0 } );
	}
	float fork = 0.06f + 0.1f * c;
	// One step per tip in turn: every branch grows at the same time.
	while( !tips.empty() && b.prims.size() < 3500 )
	{
		Tip tip = tips.front();
		tips.pop_front();
		float turn = tip.direction + rng.Range( -0.7f, 0.7f );
		Vec q      = { tip.p.x + stepLength * std::cos( turn ), tip.p.y + stepLength * std::sin( turn ) };
		if( Depth( q ) < margin )
		{
			// Turn back inside, or stop.
			Vec out = f ? Outward( *f, tip.p ) : tip.p;
			for( int attempt = 0; attempt < 4 && Depth( q ) < margin; ++attempt )
			{
				turn = std::atan2( -out.y, -out.x ) + rng.Range( -1.2f, 1.2f );
				q    = { tip.p.x + stepLength * std::cos( turn ), tip.p.y + stepLength * std::sin( turn ) };
			}
			if( Depth( q ) < margin )
				continue;
			tip.direction = turn;
		}
		else
			tip.direction += ( turn - tip.direction ) * 0.35f;
		b.Line( tip.p.x, tip.p.y, q.x, q.y );
		tip.p = q;
		if( --tip.steps <= 0 )
			continue;
		if( tip.generation < 6 && rng.Chance( fork ) )
		{
			float side = rng.Chance( 0.5f ) ? 1.0f : -1.0f;
			tips.push_back( { q, tip.direction + side * rng.Range( 0.4f, 1.0f ), (int)( (float)tip.steps * 0.6f ), tip.generation + 1 } );
		}
		tips.push_back( tip );
	}
}

// Contour lines of a terrain whose height is the depth inside the shape plus a few waves: islands that
// follow the shape, drawn from the shore up.
void Topo( Builder& b, Rng& rng, float c, float bx, float by, const Field* f )
{
	b.Place();
	float unit = f ? Thickness( *f ) : std::min( bx, by );
	if( unit <= 0.0f )
		return;
	Field g;
	if( f )
	{
		g.cols = f->cols;
		g.rows = f->rows;
		g.x0   = f->x0;
		g.y0   = f->y0;
		g.step = f->step;
	}
	else
	{
		g.step = 2.0f * std::max( bx, by ) / 64.0f;
		g.cols = (int)std::ceil( 2.0f * bx / g.step ) + 1;
		g.rows = (int)std::ceil( 2.0f * by / g.step ) + 1;
		g.x0   = -bx;
		g.y0   = -by;
	}
	float wave[ 4 ][ 3 ];// x and y wave numbers, phase
	for( auto& w : wave )
	{
		float a = rng.Range( 0.0f, TAU ), k = TAU / ( unit * rng.Range( 1.2f, 3.5f ) );
		w[ 0 ] = k * std::cos( a );
		w[ 1 ] = k * std::sin( a );
		w[ 2 ] = rng.Range( 0.0f, TAU );
	}
	g.values.resize( (size_t)g.cols * g.rows );
	float low = 1e30f, high = -1e30f;
	for( int j = 0; j < g.rows; ++j )
		for( int i = 0; i < g.cols; ++i )
		{
			Vec p       = FieldPoint( g, i, j );
			size_t idx  = (size_t)j * g.cols + i;
			float depth = f ? f->values[ idx ] : std::min( bx - std::abs( p.x ), by - std::abs( p.y ) );
			float noise = 0.0f;
			for( auto& w : wave )
				noise += 0.25f * std::sin( w[ 0 ] * p.x + w[ 1 ] * p.y + w[ 2 ] );
			float v         = depth / unit + 0.45f * noise;
			g.values[ idx ] = v;
			if( depth > 0.0f )
			{
				low  = std::min( low, v );
				high = std::max( high, v );
			}
		}
	if( high <= low )
		return;
	int levels = 4 + (int)( c * 10.0f );
	for( int l = 0; l < levels && b.prims.size() < 3500; ++l )
	{
		float level = low + ( high - low ) * ( (float)l + 0.5f ) / (float)levels;
		for( const std::vector< Vec >& line : Contours( g, level ) )
			for( size_t i = 0; i + 1 < line.size(); ++i )
			{
				const Vec &p = line[ i ], &q = line[ i + 1 ];
				if( !f || f->At( p.x, p.y ) > -f->step || f->At( q.x, q.y ) > -f->step )
					b.Line( p.x, p.y, q.x, q.y );
			}
	}
}

}//End anonymous namespace

float Field::At( float x, float y ) const
{
	float u = ( x - x0 ) / step, v = ( y - y0 ) / step;
	if( cols < 2 || rows < 2 || u < 0.0f || v < 0.0f || u > (float)( cols - 1 ) || v > (float)( rows - 1 ) )
		return -step;
	int i = std::min( (int)u, cols - 2 ), j = std::min( (int)v, rows - 2 );
	float fu = u - (float)i, fv = v - (float)j;
	const float* row0 = &values[ (size_t)j * cols + i ];
	const float* row1 = row0 + cols;
	return ( row0[ 0 ] * ( 1.0f - fu ) + row0[ 1 ] * fu ) * ( 1.0f - fv ) + ( row1[ 0 ] * ( 1.0f - fu ) + row1[ 1 ] * fu ) * fv;
}

std::vector< Prim > Generate( Style style, uint32_t seed, float complexity, float boxX, float boxY, const Field* shape )
{
	Rng rng( seed );
	Builder b;
	if( style == MIX || style >= STYLE_COUNT )
	{
		int pick = rng.Int( STYLE_COUNT - 1 );
		style    = (Style)( pick >= MIX ? pick + 1 : pick );
	}
	float c = std::min( std::max( complexity, 0.0f ), 1.0f );
	if( shape )
	{
		switch( style )
		{
		case FUTHARK: Pack( b, rng, c, *shape, Futhark ); break;
		case BINDRUNE: Pack( b, rng, c, *shape, Bindrune ); break;
		case RUNE_CIRCLE: RuneBand( b, rng, c, *shape ); break;
		case STAVE: Pack( b, rng, c, *shape, Stave ); break;
		case OGHAM: Pack( b, rng, c, *shape, Ogham ); break;
		case CIRCUIT: Circuit( b, rng, c, boxX, boxY, shape ); break;
		case CHIP: PackChips( b, rng, c, *shape ); break;
		case SIGIL: SigilShape( b, rng, c, *shape ); break;
		case CONSTELLATION: Constellation( b, rng, c, boxX, boxY, shape ); break;
		case MAZE: Maze( b, rng, c, boxX, boxY, shape ); break;
		case ALCHEMY: Pack( b, rng, c, *shape, Alchemy ); break;
		case HEXAGRAM: Bars( b, rng, c, boxX, boxY, *shape ); break;
		case SACRED: SacredShape( b, c, *shape ); break;
		case MANDALA: Pack( b, rng, c, *shape, Mandala ); break;
		case SPIRO: Pack( b, rng, c, *shape, Spiro ); break;
		case SCRIPT: Script( b, rng, c, boxX, boxY, shape ); break;
		case TRUCHET: Truchet( b, rng, c, boxX, boxY, shape ); break;
		case HEX: Hex( b, rng, c, boxX, boxY, shape ); break;
		case LIGHTNING: Lightning( b, rng, c, boxX, boxY, shape ); break;
		case TOPO: Topo( b, rng, c, boxX, boxY, shape ); break;
		default: HudShape( b, rng, c, *shape ); break;
		}
	}
	else
		switch( style )
		{
		case FUTHARK: Futhark( b, rng, c ); break;
		case BINDRUNE: Bindrune( b, rng, c ); break;
		case RUNE_CIRCLE: RuneCircle( b, rng, c ); break;
		case STAVE: Stave( b, rng, c ); break;
		case OGHAM: Ogham( b, rng, c ); break;
		case CIRCUIT: Circuit( b, rng, c, boxX, boxY, nullptr ); break;
		case CHIP: Chip( b, rng, c, boxX, boxY ); break;
		case SIGIL: Sigil( b, rng, c ); break;
		case CONSTELLATION: Constellation( b, rng, c, boxX, boxY, nullptr ); break;
		case MAZE: Maze( b, rng, c, boxX, boxY, nullptr ); break;
		case ALCHEMY: Alchemy( b, rng, c ); break;
		case HEXAGRAM: Hexagram( b, rng, c ); break;
		case SACRED: Sacred( b, rng, c ); break;
		case MANDALA: Mandala( b, rng, c ); break;
		case SPIRO: Spiro( b, rng, c ); break;
		case SCRIPT: Script( b, rng, c, boxX, boxY, nullptr ); break;
		case TRUCHET: Truchet( b, rng, c, boxX, boxY, nullptr ); break;
		case HEX: Hex( b, rng, c, boxX, boxY, nullptr ); break;
		case LIGHTNING: Lightning( b, rng, c, boxX, boxY, nullptr ); break;
		case TOPO: Topo( b, rng, c, boxX, boxY, nullptr ); break;
		default: Hud( b, rng, c ); break;
		}

	// Along the glyph in drawing order, by length; a dot counts as a short stroke.
	std::vector< Prim >& prims = b.prims;
	std::vector< float > lengths;
	float total = 0.0f;
	for( const Prim& p : prims )
	{
		float length = p.type == LINE ? std::hypot( p.bx - p.ax, p.by - p.ay )
		             : p.type == ARC  ? p.radius * std::abs( p.by - p.bx )
		                              : 0.1f;
		lengths.push_back( length );
		total += length;
	}
	float along = 0.0f;
	for( size_t i = 0; i < prims.size(); ++i )
	{
		prims[ i ].alongStart = along / total;
		along += lengths[ i ];
		prims[ i ].alongEnd = along / total;
	}
	return prims;
}

}//End namespace glyphs

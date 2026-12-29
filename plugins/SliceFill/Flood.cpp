#include "Flood.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <queue>

namespace
{
const float FAR_AWAY = 1e30f;
// Time to cross a pixel of void, against 1 for a pixel of the shape.
const float LEAP_COST = 0.5f;
// Time to cross a pixel along the thinnest veins, and how far apart the places they look for are, against
// the radius of the shape.
const float VEIN_COST    = 0.25f;
const float VEIN_SPACING = 0.42f;

float Lattice( int x, int y )
{
	uint32_t n = (uint32_t)x * 1973u + (uint32_t)y * 9277u + 26699u;
	n          = ( n ^ 61u ) ^ ( n >> 16 );
	n *= 9u;
	n ^= n >> 4;
	n *= 0x27d4eb2du;
	n ^= n >> 15;
	return (float)( n & 0xffffffu ) / (float)0x800000 - 1.0f;
}

// Smooth noise, -1 to 1.
float Noise( float x, float y )
{
	float fx = std::floor( x ), fy = std::floor( y );
	int ix = (int)fx, iy = (int)fy;
	fx     = x - fx;
	fy     = y - fy;
	fx     = fx * fx * ( 3.0f - 2.0f * fx );
	fy     = fy * fy * ( 3.0f - 2.0f * fy );
	float a = Lattice( ix, iy ) + ( Lattice( ix + 1, iy ) - Lattice( ix, iy ) ) * fx;
	float b = Lattice( ix, iy + 1 ) + ( Lattice( ix + 1, iy + 1 ) - Lattice( ix, iy + 1 ) ) * fx;
	return a + ( b - a ) * fy;
}

// Distance from each inside cell to the void, in pixels (two-pass chamfer).
std::vector< float > WallDistance( const flood::Grid& grid )
{
	const int w = grid.cols, h = grid.rows;
	const float side = grid.cell, diagonal = grid.cell * 1.41421356f;
	std::vector< float > d( grid.inside.size() );
	for( size_t i = 0; i < d.size(); ++i )
		d[ i ] = grid.inside[ i ] ? FAR_AWAY : 0.0f;
	auto Closer = [ & ]( int x, int y, int dx, int dy, float step ) {
		int nx = x + dx, ny = y + dy;
		float beyond = nx < 0 || ny < 0 || nx >= w || ny >= h ? 0.0f : d[ (size_t)ny * w + nx ];
		float& here  = d[ (size_t)y * w + x ];
		here         = std::min( here, beyond + step );
	};
	for( int y = 0; y < h; ++y )
		for( int x = 0; x < w; ++x )
		{
			Closer( x, y, -1, 0, side );
			Closer( x, y, 0, -1, side );
			Closer( x, y, -1, -1, diagonal );
			Closer( x, y, 1, -1, diagonal );
		}
	for( int y = h - 1; y >= 0; --y )
		for( int x = w - 1; x >= 0; --x )
		{
			Closer( x, y, 1, 0, side );
			Closer( x, y, 0, 1, side );
			Closer( x, y, 1, 1, diagonal );
			Closer( x, y, -1, 1, diagonal );
		}
	return d;
}

// Numbers the connected parts of the shape from 0; -1 in the void.
std::vector< int > Label( const flood::Grid& grid, int& count )
{
	std::vector< int > part( grid.inside.size(), -1 );
	std::vector< int > stack;
	count = 0;
	for( size_t start = 0; start < part.size(); ++start )
	{
		if( !grid.inside[ start ] || part[ start ] >= 0 )
			continue;
		part[ start ] = count;
		stack.push_back( (int)start );
		while( !stack.empty() )
		{
			int i = stack.back();
			stack.pop_back();
			int x = i % grid.cols, y = i / grid.cols;
			auto Visit = [ & ]( int n ) {
				if( grid.inside[ n ] && part[ n ] < 0 )
				{
					part[ n ] = count;
					stack.push_back( n );
				}
			};
			if( x > 0 )
				Visit( i - 1 );
			if( x + 1 < grid.cols )
				Visit( i + 1 );
			if( y > 0 )
				Visit( i - grid.cols );
			if( y + 1 < grid.rows )
				Visit( i + grid.cols );
		}
		++count;
	}
	return part;
}

// Which pixels have their centre in the shape.
struct Mask
{
	int x0, y0, w, h;
	std::vector< char > bits;

	bool At( float px, float py ) const
	{
		int x = (int)std::floor( px ) - x0, y = (int)std::floor( py ) - y0;
		return x >= 0 && y >= 0 && x < w && y < h && bits[ (size_t)y * w + x ];
	}
};

Mask PixelMask( const flood::Grid& grid, const std::vector< float >& triangles )
{
	Mask mask;
	mask.x0 = (int)std::floor( grid.x0 );
	mask.y0 = (int)std::floor( grid.y0 );
	mask.w  = (int)std::ceil( (float)grid.cols * grid.cell ) + 2;
	mask.h  = (int)std::ceil( (float)grid.rows * grid.cell ) + 2;
	mask.bits.assign( (size_t)mask.w * mask.h, 0 );
	for( size_t t = 0; t + 5 < triangles.size(); t += 6 )
	{
		const float* v = &triangles[ t ];
		int ya = (int)std::floor( std::min( { v[ 1 ], v[ 3 ], v[ 5 ] } ) ), yb = (int)std::ceil( std::max( { v[ 1 ], v[ 3 ], v[ 5 ] } ) );
		for( int y = ya; y <= yb; ++y )
		{
			// The span of the triangle on this row of pixel centres.
			float cy = (float)y + 0.5f, from = FAR_AWAY, to = -FAR_AWAY;
			for( int k = 0; k < 3; ++k )
			{
				const float *a = v + 2 * k, *b = v + 2 * ( ( k + 1 ) % 3 );
				if( ( a[ 1 ] > cy ) == ( b[ 1 ] > cy ) )
					continue;
				float x = a[ 0 ] + ( cy - a[ 1 ] ) * ( b[ 0 ] - a[ 0 ] ) / ( b[ 1 ] - a[ 1 ] );
				from    = std::min( from, x );
				to      = std::max( to, x );
			}
			if( from > to )
				continue;
			for( int x = (int)std::ceil( from - 0.5f ); (float)x + 0.5f <= to; ++x )
				mask.bits[ (size_t)( y - mask.y0 ) * mask.w + ( x - mask.x0 ) ] = 1;
		}
	}
	return mask;
}

flood::Point NearestOnSegment( const float* s, float px, float py )
{
	float abx = s[ 2 ] - s[ 0 ], aby = s[ 3 ] - s[ 1 ];
	float t   = std::clamp( ( ( px - s[ 0 ] ) * abx + ( py - s[ 1 ] ) * aby ) / std::max( abx * abx + aby * aby, 1e-12f ), 0.0f, 1.0f );
	return { s[ 0 ] + abx * t, s[ 1 ] + aby * t };
}

// The edges without the borders between merged slices: those with the shape on both sides, across a
// gap up to bridge wide.
std::vector< float > OuterEdges( const Mask& mask, const std::vector< float >& edges, float bridge )
{
	std::vector< float > kept = edges;
	if( bridge > 0.0f )
	{
		// Cut in short pieces: a neighbour may share only a part of an edge.
		kept.clear();
		for( size_t i = 0; i + 3 < edges.size(); i += 4 )
		{
			float dx = edges[ i + 2 ] - edges[ i ], dy = edges[ i + 3 ] - edges[ i + 1 ];
			float length = std::hypot( dx, dy );
			if( length <= 0.0f )
				continue;
			int pieces = (int)std::ceil( length / bridge );
			for( int k = 0; k < pieces; ++k )
			{
				float s = (float)k / (float)pieces, e = (float)( k + 1 ) / (float)pieces;
				float mx = edges[ i ] + dx * 0.5f * ( s + e ), my = edges[ i + 1 ] + dy * 0.5f * ( s + e );
				bool left = false, right = false;
				for( float d = 1.0f; d <= bridge; d += 1.0f )
				{
					float nx = -dy / length * d, ny = dx / length * d;
					left  = left || mask.At( mx + nx, my + ny );
					right = right || mask.At( mx - nx, my - ny );
				}
				if( !left || !right )
					kept.insert( kept.end(), { edges[ i ] + dx * s, edges[ i + 1 ] + dy * s, edges[ i ] + dx * e, edges[ i + 1 ] + dy * e } );
			}
		}
	}
	return kept;
}

// For each cell of the grid, its nearest point on the edges and the distance to it, in pixels.
void NearestEdges( const flood::Grid& grid, const std::vector< float >& kept, std::vector< float >& distance, std::vector< flood::Point >& foot )
{
	// The nearest edge of each cell: known on the edges, then handed from cell to cell.
	const int w = grid.cols, h = grid.rows;
	const size_t size = (size_t)w * h;
	auto Centre = [ & ]( int x, int y ) { return flood::Point{ grid.x0 + ( (float)x + 0.5f ) * grid.cell, grid.y0 + ( (float)y + 0.5f ) * grid.cell }; };
	std::vector< int > nearest( size, -1 );
	distance.assign( size, FAR_AWAY );
	foot.assign( size, flood::Point{ 0.0f, 0.0f } );
	auto Try = [ & ]( int x, int y, int edge ) {
		if( edge < 0 )
			return;
		size_t i = (size_t)y * w + x;
		if( nearest[ i ] == edge )
			return;
		flood::Point c = Centre( x, y ), f = NearestOnSegment( &kept[ (size_t)edge * 4 ], c.x, c.y );
		float d = std::hypot( c.x - f.x, c.y - f.y );
		if( d < distance[ i ] )
		{
			distance[ i ] = d;
			foot[ i ]     = f;
			nearest[ i ]       = edge;
		}
	};
	for( size_t e = 0; e + 3 < kept.size(); e += 4 )
	{
		const float* s = &kept[ e ];
		int steps      = (int)( std::hypot( s[ 2 ] - s[ 0 ], s[ 3 ] - s[ 1 ] ) / ( 0.5f * grid.cell ) ) + 1;
		for( int k = 0; k <= steps; ++k )
		{
			float t = (float)k / (float)steps;
			int x   = std::clamp( (int)( ( s[ 0 ] + ( s[ 2 ] - s[ 0 ] ) * t - grid.x0 ) / grid.cell ), 0, w - 1 );
			int y   = std::clamp( (int)( ( s[ 1 ] + ( s[ 3 ] - s[ 1 ] ) * t - grid.y0 ) / grid.cell ), 0, h - 1 );
			Try( x, y, (int)( e / 4 ) );
		}
	}
	auto From = [ & ]( int x, int y, int dx, int dy ) {
		if( x + dx >= 0 && y + dy >= 0 && x + dx < w && y + dy < h )
			Try( x, y, nearest[ (size_t)( y + dy ) * w + x + dx ] );
	};
	for( int pass = 0; pass < 2; ++pass )
	{
		for( int y = 0; y < h; ++y )
		{
			for( int x = 0; x < w; ++x )
				From( x, y, -1, 0 ), From( x, y, -1, -1 ), From( x, y, 0, -1 ), From( x, y, 1, -1 );
			for( int x = w - 1; x >= 0; --x )
				From( x, y, 1, 0 );
		}
		for( int y = h - 1; y >= 0; --y )
		{
			for( int x = w - 1; x >= 0; --x )
				From( x, y, 1, 0 ), From( x, y, 1, 1 ), From( x, y, 0, 1 ), From( x, y, -1, 1 );
			for( int x = 0; x < w; ++x )
				From( x, y, -1, 0 );
		}
	}
}

// Fast marching: cells are settled in the order the liquid reaches them. Fills arrival and length.
// cost: time to cross each cell. away: from the source to each inside cell, in pixels.
// veins: which cells are veins, to fill lag too; or empty.
void March( flood::Grid& grid, const std::vector< float >& cost, const std::vector< float >& away, const std::vector< int >& part, int parts, const std::vector< char >& veins )
{
	const int w = grid.cols, h = grid.rows;
	const size_t size = grid.inside.size();
	grid.arrival.assign( size, FAR_AWAY );
	grid.lag.assign( veins.size(), 0.0f );
	using Entry = std::pair< float, int >;
	std::priority_queue< Entry, std::vector< Entry >, std::greater< Entry > > front;
	std::vector< char > settled( size, 0 );
	std::vector< char > entered( parts, 0 );
	// From a source in the void, the liquid comes as a circle around it: it enters every part of
	// the shape that is about as near as the nearest, so that it starts on all sides of the source.
	const size_t closest = std::min_element( away.begin(), away.end() ) - away.begin();
	const float nearest  = away[ closest ];
	const float reach    = nearest > grid.cell ? 1.25f * nearest + 2.0f * grid.cell : nearest;
	for( size_t i = 0; i < size; ++i )
		if( away[ i ] <= reach )
		{
			grid.arrival[ i ]    = away[ i ] - nearest;
			entered[ part[ i ] ] = 1;
			front.push( { grid.arrival[ i ], (int)i } );
		}
	grid.length = grid.cell;
	while( !front.empty() )
	{
		Entry top = front.top();
		front.pop();
		int i = top.second;
		if( settled[ i ] )
			continue;
		settled[ i ] = 1;
		if( grid.inside[ i ] )
			grid.length = std::max( grid.length, top.first );

		// When cell n is reached, from its settled neighbours. Inside, those of the void do not count.
		auto Settled = [ & ]( int x, int y, bool inside ) {
			if( x < 0 || y < 0 || x >= w || y >= h )
				return FAR_AWAY;
			size_t k = (size_t)y * w + x;
			return settled[ k ] && ( !inside || grid.inside[ k ] ) ? grid.arrival[ k ] : FAR_AWAY;
		};
		auto Reach = [ & ]( int x, int y ) {
			if( x < 0 || y < 0 || x >= w || y >= h )
				return;
			int n = y * w + x;
			if( settled[ n ] )
				return;
			bool inside = grid.inside[ n ] != 0;
			float t;
			if( inside && !grid.inside[ i ] )
			{
				// Landing on another part of the shape, only once: it then fills from there.
				if( entered[ part[ n ] ] )
					return;
				entered[ part[ n ] ] = 1;
				t                    = top.first + cost[ n ];
			}
			else
			{
				float a = std::min( Settled( x - 1, y, inside ), Settled( x + 1, y, inside ) );
				float b = std::min( Settled( x, y - 1, inside ), Settled( x, y + 1, inside ) );
				float c = cost[ n ];
				t       = std::abs( a - b ) >= c ? std::min( a, b ) + c
				                                 : 0.5f * ( a + b + std::sqrt( 2.0f * c * c - ( a - b ) * ( a - b ) ) );
			}
			if( t < grid.arrival[ n ] )
			{
				grid.arrival[ n ] = t;
				front.push( { t, n } );
			}
		};
		int x = i % w, y = i / w;
		if( !veins.empty() && grid.inside[ i ] && !veins[ i ] )
		{
			// As late as the neighbour the liquid came from, and the time from there.
			int from = i;
			for( int n : { x > 0 ? i - 1 : i, x + 1 < w ? i + 1 : i, y > 0 ? i - w : i, y + 1 < h ? i + w : i } )
				if( settled[ n ] && grid.inside[ n ] && grid.arrival[ n ] < grid.arrival[ from ] )
					from = n;
			grid.lag[ i ] = grid.lag[ from ] + grid.arrival[ i ] - grid.arrival[ from ];
		}
		Reach( x - 1, y );
		Reach( x + 1, y );
		Reach( x, y - 1 );
		Reach( x, y + 1 );
	}
}

// Lowers the cost along veins that look for their way through the shape, as a slime mould does: the
// quickest paths, over uneven ground, from the source to places scattered all over the shape. They
// share their beginnings, so they branch. The liquid runs along them and thickens from there.
// Returns which cells are veins.
std::vector< char > GrowVeins( const flood::Grid& grid, const std::vector< float >& wall, std::vector< float >& cost, const std::vector< float >& away,
                             const std::vector< int >& part, int parts, float organic, float scale )
{
	const int w = grid.cols, h = grid.rows;
	const size_t size  = grid.inside.size();
	const float spacing = std::max( grid.radius * scale * VEIN_SPACING, 8.0f * grid.cell );
	flood::Grid ground  = grid;
	std::vector< float > effort( cost );
	for( int y = 0; y < h; ++y )
		for( int x = 0; x < w; ++x )
		{
			size_t i = (size_t)y * w + x;
			if( !grid.inside[ i ] )
				continue;
			float px = ( grid.x0 + (float)x * grid.cell ) / spacing, py = ( grid.y0 + (float)y * grid.cell ) / spacing;
			float n  = 0.6f * Noise( px * 1.3f + 71.0f, py * 1.3f + 13.0f ) + 0.4f * Noise( px * 3.1f + 5.0f, py * 3.1f + 47.0f );
			// Along the walls the going is hard: veins keep to the middle.
			float hug   = std::max( 1.0f - wall[ i ] / ( 0.35f * grid.radius ), 0.0f );
			effort[ i ] = grid.cell * std::exp( ( 1.0f + 2.0f * organic ) * n + 1.5f * hug );
		}
	March( ground, effort, away, part, parts, {} );

	// How many paths go through each cell, followed back from each place to the source.
	std::vector< int > flow( size, 0 );
	for( int gy = 0; (float)gy * spacing < (float)h * grid.cell; ++gy )
		for( int gx = 0; (float)gx * spacing < (float)w * grid.cell; ++gx )
		{
			int x = (int)( ( (float)gx + 0.5f + 0.45f * Lattice( gx + 101, gy + 7 ) ) * spacing / grid.cell );
			int y = (int)( ( (float)gy + 0.5f + 0.45f * Lattice( gx + 11, gy + 211 ) ) * spacing / grid.cell );
			if( x >= w || y >= h || !grid.inside[ (size_t)y * w + x ] )
				continue;
			while( true )
			{
				size_t i = (size_t)y * w + x;
				++flow[ i ];
				int bx = x, by = y;
				float best = 0.0f;
				bool within = false;// whether the best is in the shape: the void only when leaping, not to go along a wall
				for( int dy = -1; dy <= 1; ++dy )
					for( int dx = -1; dx <= 1; ++dx )
					{
						if( x + dx < 0 || y + dy < 0 || x + dx >= w || y + dy >= h || ( dx == 0 && dy == 0 ) )
							continue;
						// The steepest way down.
						float drop = ( ground.arrival[ i ] - ground.arrival[ (size_t)( y + dy ) * w + x + dx ] ) / ( dx != 0 && dy != 0 ? 1.41421356f : 1.0f );
						bool in    = grid.inside[ (size_t)( y + dy ) * w + x + dx ] != 0;
						bool rather = grid.inside[ i ] && in != within ? in : drop > best;
						if( drop > 0.0f && rather )
							best = drop, bx = x + dx, by = y + dy, within = in;
					}
				if( best <= 0.0f )
					break;
				x = bx;
				y = by;
			}
		}
	std::vector< char > veins( size, 0 );
	for( int y = 0; y < h; ++y )
		for( int x = 0; x < w; ++x )
		{
			// A cell wider on each side: the liquid does not cross corners.
			int paths = 0;
			for( int ny = std::max( y - 1, 0 ); ny <= std::min( y + 1, h - 1 ); ++ny )
				for( int nx = std::max( x - 1, 0 ); nx <= std::min( x + 1, w - 1 ); ++nx )
					paths = std::max( paths, flow[ (size_t)ny * w + nx ] );
			size_t i = (size_t)y * w + x;
			// The more paths share a vein, the faster it carries.
			if( paths > 0 && grid.inside[ i ] )
			{
				veins[ i ] = 1;
				cost[ i ]  = std::min( cost[ i ], grid.cell * VEIN_COST / std::min( std::pow( (float)paths, 0.25f ), 2.5f ) );
			}
		}
	return veins;
}

}//End anonymous namespace

flood::Grid flood::Rasterise( const std::vector< float >& triangles, float cell, float bridge )
{
	Grid grid;
	Point low{ FAR_AWAY, FAR_AWAY }, high{ -FAR_AWAY, -FAR_AWAY };
	for( size_t i = 0; i + 1 < triangles.size(); i += 2 )
	{
		low  = { std::min( low.x, triangles[ i ] ), std::min( low.y, triangles[ i + 1 ] ) };
		high = { std::max( high.x, triangles[ i ] ), std::max( high.y, triangles[ i + 1 ] ) };
	}
	// At least one cell is added around the shape: the four cells around any of its pixels are
	// then inside, and the shader never blends an arrival with the void's.
	const int grow = std::max( 1, (int)std::ceil( 0.5f * bridge / cell ) );
	grid.cell      = cell;
	grid.x0        = low.x - (float)( grow + 1 ) * cell;
	grid.y0        = low.y - (float)( grow + 1 ) * cell;
	grid.cols      = (int)std::ceil( ( high.x - grid.x0 ) / cell ) + grow + 1;
	grid.rows      = (int)std::ceil( ( high.y - grid.y0 ) / cell ) + grow + 1;
	std::vector< char > covered( (size_t)grid.cols * grid.rows, 0 );
	for( size_t t = 0; t + 5 < triangles.size(); t += 6 )
	{
		// In cells.
		float x[ 3 ], y[ 3 ];
		for( int k = 0; k < 3; ++k )
		{
			x[ k ] = ( triangles[ t + 2 * k ] - grid.x0 ) / cell;
			y[ k ] = ( triangles[ t + 2 * k + 1 ] - grid.y0 ) / cell;
		}
		float turn = ( x[ 1 ] - x[ 0 ] ) * ( y[ 2 ] - y[ 0 ] ) - ( y[ 1 ] - y[ 0 ] ) * ( x[ 2 ] - x[ 0 ] );
		if( turn == 0.0f )
			continue;
		float sign = turn > 0.0f ? 1.0f : -1.0f;
		int xa = (int)std::min( { x[ 0 ], x[ 1 ], x[ 2 ] } ), xb = std::min( (int)std::max( { x[ 0 ], x[ 1 ], x[ 2 ] } ), grid.cols - 1 );
		int ya = (int)std::min( { y[ 0 ], y[ 1 ], y[ 2 ] } ), yb = std::min( (int)std::max( { y[ 0 ], y[ 1 ], y[ 2 ] } ), grid.rows - 1 );
		for( int cy = ya; cy <= yb; ++cy )
			for( int cx = xa; cx <= xb; ++cx )
			{
				// The cell misses the triangle if it is wholly outside one of its sides.
				bool hit = true;
				for( int k = 0; k < 3 && hit; ++k )
				{
					int n    = ( k + 1 ) % 3;
					float ex = ( x[ n ] - x[ k ] ) * sign, ey = ( y[ n ] - y[ k ] ) * sign;
					float d  = ex * ( (float)cy + 0.5f - y[ k ] ) - ey * ( (float)cx + 0.5f - x[ k ] );
					hit      = d + 0.5f * ( std::abs( ex ) + std::abs( ey ) ) >= 0.0f;
				}
				if( hit )
					covered[ (size_t)cy * grid.cols + cx ] = 1;
			}
	}
	// Grown sideways, then up and down.
	std::vector< char > wide( covered.size(), 0 );
	grid.inside.assign( covered.size(), 0 );
	for( int y = 0; y < grid.rows; ++y )
		for( int x = 0; x < grid.cols; ++x )
			if( covered[ (size_t)y * grid.cols + x ] )
				for( int k = std::max( 0, x - grow ); k <= std::min( grid.cols - 1, x + grow ); ++k )
					wide[ (size_t)y * grid.cols + k ] = 1;
	for( int y = 0; y < grid.rows; ++y )
		for( int x = 0; x < grid.cols; ++x )
			if( wide[ (size_t)y * grid.cols + x ] )
				for( int k = std::max( 0, y - grow ); k <= std::min( grid.rows - 1, y + grow ); ++k )
					grid.inside[ (size_t)k * grid.cols + x ] = 1;
	return grid;
}

void flood::KeepOutline( Grid& grid, const std::vector< float >& triangles, const std::vector< float >& edges, float bridge )
{
	const int w = grid.cols, h = grid.rows;
	const Mask mask = PixelMask( grid, triangles );
	NearestEdges( grid, OuterEdges( mask, edges, bridge ), grid.distance, grid.foot );
	auto Centre = [ & ]( int x, int y ) { return Point{ grid.x0 + ( (float)x + 0.5f ) * grid.cell, grid.y0 + ( (float)y + 0.5f ) * grid.cell }; };

	grid.radius = grid.cell;
	for( int y = 0; y < h; ++y )
		for( int x = 0; x < w; ++x )
		{
			size_t i = (size_t)y * w + x;
			Point c  = Centre( x, y );
			float& d = grid.distance[ i ];
			if( mask.At( c.x, c.y ) )
				grid.radius = std::max( grid.radius, d );
			// Wide enough for the cells around any point of the outline to be kept.
			if( d > 1.5f * grid.cell )
				grid.inside[ i ] = 0;
			// Further out is either never drawn, or a closed gap between slices.
			else if( !mask.At( c.x, c.y ) )
				d = -d;
		}
}

void flood::Pour( Grid& grid, Point source, float organic, float scale, bool blob )
{
	const int w = grid.cols, h = grid.rows;
	const size_t size = grid.inside.size();
	grid.arrival.assign( size, FAR_AWAY );
	std::vector< float > wall = WallDistance( grid );
	const bool outline        = !grid.distance.empty();
	if( !outline )
		grid.radius = std::max( *std::max_element( wall.begin(), wall.end() ), grid.cell );
	int parts                 = 0;
	std::vector< int > part   = Label( grid, parts );
	if( parts == 0 )
		return;

	// Time to cross each cell.
	std::vector< float > cost( size );
	const float patch = std::max( grid.radius * scale, 2.0f * grid.cell );
	std::vector< float > away( size, FAR_AWAY );// from the source, in pixels
	for( int y = 0; y < h; ++y )
		for( int x = 0; x < w; ++x )
		{
			size_t i = (size_t)y * w + x;
			if( !grid.inside[ i ] )
			{
				cost[ i ] = grid.cell * LEAP_COST;
				continue;
			}
			float px = grid.x0 + ( (float)x + 0.5f ) * grid.cell, py = grid.y0 + ( (float)y + 0.5f ) * grid.cell;
			away[ i ] = std::hypot( px - source.x, py - source.y );
			float n    = 0.7f * Noise( px / patch, py / patch ) + 0.3f * Noise( px / patch * 2.7f + 31.4f, py / patch * 2.7f + 15.9f );
			float drag = outline ? 0.0f : std::max( 1.0f - wall[ i ] / ( 0.6f * grid.radius ), 0.0f );
			cost[ i ]  = grid.cell * std::exp( -1.6f * organic * n ) / ( 1.0f - 0.5f * organic * drag );
		}

	std::vector< char > veins;
	if( blob && !outline )
		veins = GrowVeins( grid, wall, cost, away, part, parts, organic, scale );
	if( !veins.empty() )
		// Leaps keep pace with the veins.
		for( size_t i = 0; i < size; ++i )
			if( !grid.inside[ i ] )
				cost[ i ] = grid.cell * VEIN_COST;
	March( grid, cost, away, part, parts, veins );
	grid.exploring = grid.longestLag = 0.0f;
	for( size_t i = 0; i < grid.lag.size(); ++i )
		if( grid.inside[ i ] )
		{
			grid.exploring  = std::max( grid.exploring, grid.arrival[ i ] - grid.lag[ i ] );
			grid.longestLag = std::max( grid.longestLag, grid.lag[ i ] );
		}

	if( !outline )
		return;
	// Every cell is reached when its nearest point of the outline is: the front crosses the band
	// straight, however thick it is drawn.
	const std::vector< float > along = grid.arrival;
	for( size_t i = 0; i < size; ++i )
	{
		float gx = ( grid.foot[ i ].x - grid.x0 ) / grid.cell - 0.5f, gy = ( grid.foot[ i ].y - grid.y0 ) / grid.cell - 0.5f;
		int x    = std::clamp( (int)gx, 0, w - 2 ), y = std::clamp( (int)gy, 0, h - 2 );
		float fx = gx - (float)x, fy = gy - (float)y;
		const float* a = &along[ (size_t)y * w + x ];
		grid.arrival[ i ] = ( a[ 0 ] + ( a[ 1 ] - a[ 0 ] ) * fx ) * ( 1.0f - fy ) + ( a[ w ] + ( a[ w + 1 ] - a[ w ] ) * fx ) * fy;
	}
}

flood::Grid flood::Surround( const Grid& grid, const std::vector< float >& triangles, const std::vector< float >& edges, float bridge, float margin, Point low, Point high )
{
	// Cells added on each side.
	auto Added = [ & ]( float room ) { return std::max( (int)std::ceil( std::min( margin, room ) / grid.cell ), 0 ); };
	const int left = Added( grid.x0 - low.x ), down = Added( grid.y0 - low.y );
	const int right = Added( high.x - grid.x0 - (float)grid.cols * grid.cell ), up = Added( high.y - grid.y0 - (float)grid.rows * grid.cell );
	Grid wide;
	wide.cell   = grid.cell;
	wide.length = grid.length;
	wide.radius = grid.radius;
	wide.exploring  = grid.exploring;
	wide.longestLag = grid.longestLag;
	wide.x0   = grid.x0 - (float)left * grid.cell;
	wide.y0   = grid.y0 - (float)down * grid.cell;
	wide.cols = grid.cols + left + right;
	wide.rows = grid.rows + down + up;

	const Mask mask = PixelMask( grid, triangles );
	NearestEdges( wide, OuterEdges( mask, edges, bridge ), wide.border, wide.foot );
	const size_t size = wide.border.size();
	wide.arrival.assign( size, FAR_AWAY );
	wide.lag.assign( size, 0.0f );
	wide.distance.assign( size, 0.0f );
	// An inside cell with its centre out of the shape is this near to the edge, or in a closed gap.
	const float fringe = 0.5f * bridge + 3.0f * grid.cell;
	for( int y = 0; y < wide.rows; ++y )
		for( int x = 0; x < wide.cols; ++x )
		{
			size_t i = (size_t)y * wide.cols + x;
			int gx = x - left, gy = y - down;
			bool known  = gx >= 0 && gy >= 0 && gx < grid.cols && gy < grid.rows;
			bool inside = known && grid.inside[ (size_t)gy * grid.cols + gx ];
			bool within = mask.At( wide.x0 + ( (float)x + 0.5f ) * wide.cell, wide.y0 + ( (float)y + 0.5f ) * wide.cell );
			if( !within && !( inside && wide.border[ i ] > fringe ) )
				wide.border[ i ] = -wide.border[ i ];
			// With KeepOutline(), what is not inside may still be in the shape.
			wide.distance[ i ] = !grid.distance.empty() && known ? grid.distance[ (size_t)gy * grid.cols + gx ] : wide.border[ i ];
			if( inside || within )
			{
				if( known )
				{
					wide.arrival[ i ] = grid.arrival[ (size_t)gy * grid.cols + gx ];
					wide.lag[ i ]     = grid.lag.empty() ? 0.0f : grid.lag[ (size_t)gy * grid.cols + gx ];
				}
				continue;
			}
			// Between the cells around the nearest point of the edge.
			float fx = ( wide.foot[ i ].x - grid.x0 ) / grid.cell - 0.5f, fy = ( wide.foot[ i ].y - grid.y0 ) / grid.cell - 0.5f;
			gx = (int)std::floor( fx );
			gy = (int)std::floor( fy );
			fx -= (float)gx;
			fy -= (float)gy;
			float arrival = 0.0f, lag = 0.0f, total = 0.0f;
			for( int k = 0; k < 4; ++k )
			{
				int nx = gx + k % 2, ny = gy + k / 2;
				if( nx < 0 || ny < 0 || nx >= grid.cols || ny >= grid.rows || !grid.inside[ (size_t)ny * grid.cols + nx ] )
					continue;
				size_t n     = (size_t)ny * grid.cols + nx;
				float weight = ( k % 2 ? fx : 1.0f - fx ) * ( k / 2 ? fy : 1.0f - fy ) + 1e-4f;
				arrival += weight * grid.arrival[ n ];
				lag += grid.lag.empty() ? 0.0f : weight * grid.lag[ n ];
				total += weight;
			}
			if( total > 0.0f )
			{
				wide.arrival[ i ] = arrival / total;
				wide.lag[ i ]     = lag / total;
			}
		}
	return wide;
}

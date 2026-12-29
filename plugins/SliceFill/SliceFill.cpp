#include "SliceFill.h"
#include <algorithm>
#include <cmath>
using namespace ffglqs;
using namespace ffglex;
using flood::Point;

static PluginInstance pluginInstance = Effect::CreatePlugin< SliceFill >( tahua::MakePluginInfo() );

namespace
{
// Cells are stored one per texel in rows of this many texels.
const int TEXELS_PER_ROW = 1024;
const int VERTEX_FLOATS  = 12;
// Cells shared by all the pools' grids: more follows the shapes more closely, but takes longer.
const float CELL_BUDGET = 250000.0f;
// Merge: slices closer than this, in pixels of the layer, touch.
const float NEIGHBOUR_GAP = 8.0f;
// How far out of the shapes Dispersion goes at most, against their radius. The shader has it too.
const float LARGEST_SPILL = 0.8f;

enum Mode
{
	MODE_EACH,
	MODE_MERGE
};

enum Spread
{
	SPREAD_FLOW,
	SPREAD_BLOB
};

enum Animation
{
	ANIMATION_MANUAL,
	ANIMATION_FILL,
	ANIMATION_FILL_DRAIN
};

// Unused: the quickstart compiles it, but drawing is done by the shaders below.
const char unusedFragmentShader[] = R"(
void main()
{
	fragColor = vec4( 0.0 );
}
)";

const char fillVertexShader[] = R"(
#version 410 core
layout( location = 0 ) in vec2 position;// in pixels
layout( location = 1 ) in vec3 origin;  // low corner of the grid x, y in pixels, first texel
layout( location = 2 ) in vec3 cells;   // cells across, up, size in pixels
layout( location = 3 ) in vec4 extent;  // last arrival, radius of the shape, in pixels; blob: last vein, longest lag
uniform vec2 resolution;
out vec2 pixel;
flat out vec3 gridOrigin;
flat out vec3 gridCells;
flat out float travel;
flat out float radius;
flat out vec2 veins;

void main()
{
	gl_Position = vec4( position / resolution * 2.0 - 1.0, 0.0, 1.0 );
	pixel       = position;
	gridOrigin  = origin;
	gridCells   = cells;
	travel      = extent.x;
	radius      = extent.y;
	veins       = extent.zw;
}
)";

// In two parts: MSVC limits the length of a string literal.
const char fillFragmentHeader[] = R"(
#version 410 core
uniform sampler2D arrivals;
uniform vec4 color;
uniform vec2 levels;// how much of the shapes is filled, and drained; filled goes on past 1
uniform float organic;
uniform bool blob;
uniform float blobThickness;
uniform float spreadSpeed;
uniform float scale;
uniform float thickness;// of the outline in pixels, 0 to fill the whole shape
uniform float softness;
uniform float dispersion;
uniform float extrude;
uniform float emissive;
uniform float relief;
uniform float seconds;
uniform float beats;
uniform vec3 accent;
uniform int style;
in vec2 pixel;
flat in vec3 gridOrigin;
flat in vec3 gridCells;
flat in float travel;
flat in float radius;
flat in vec2 veins;// blob: when the last one is reached, longest lag behind them
out vec4 fragColor;

float Lattice( ivec2 p )
{
	uint n = uint( p.x ) * 1973u + uint( p.y ) * 9277u + 26699u;
	n      = ( n ^ 61u ) ^ ( n >> 16 );
	n *= 9u;
	n ^= n >> 4;
	n *= 0x27d4eb2du;
	n ^= n >> 15;
	return float( n & 0xffffffu ) / 8388608.0 - 1.0;
}

// Smooth noise, -1 to 1.
float Noise( vec2 p )
{
	ivec2 i = ivec2( floor( p ) );
	vec2 f  = fract( p );
	f       = f * f * f * ( f * ( f * 6.0 - 15.0 ) + 10.0 );
	return mix( mix( Lattice( i ), Lattice( i + ivec2( 1, 0 ) ), f.x ),
	            mix( Lattice( i + ivec2( 0, 1 ) ), Lattice( i + ivec2( 1, 1 ) ), f.x ), f.y );
}

// Four octaves, each turned so that their lattices do not line up. Stays within -1 to 1.
float Fractal( vec2 p )
{
	float sum = 0.0, weight = 0.5333;
	for( int i = 0; i < 4; ++i )
	{
		sum += weight * Noise( p );
		p = mat2( 1.6, 1.2, -1.2, 1.6 ) * p + 17.3;
		weight *= 0.5;
	}
	return sum;
}

vec3 Cell( ivec2 c )
{
	c     = clamp( c, ivec2( 0 ), ivec2( gridCells.xy ) - 1 );
	int k = int( gridOrigin.z ) + c.y * int( gridCells.x ) + c.x;
	return texelFetch( arrivals, ivec2( k % 1024, k / 1024 ), 0 ).rgb;
}

// Weights of the four cells around, for a cubic B-spline.
vec4 Spline( float t )
{
	float s = 1.0 - t;
	return vec4( s * s * s, 4.0 - 3.0 * t * t * ( 2.0 - t ), 4.0 - 3.0 * s * s * ( 2.0 - s ), t * t * t ) / 6.0;
}

// When the liquid gets to p, in pixels travelled; then with outline how far p is from the edge, or
// with blob how long after the nearest vein that is; then how far p is from the edge of the shape,
// negative outside.
vec3 Arrival( vec2 p )
{
	vec2 g  = ( p - gridOrigin.xy ) / gridCells.z - 0.5;
	ivec2 i = ivec2( floor( g ) );
	vec2 f  = fract( g );
	if( extrude > 0.0 )
	{
		// Smoother, as light shows every crease.
		vec3 sum = vec3( 0.0 );
		vec4 wx = Spline( f.x ), wy = Spline( f.y );
		for( int y = 0; y < 4; ++y )
			for( int x = 0; x < 4; ++x )
				sum += wx[ x ] * wy[ y ] * Cell( i + ivec2( x, y ) - 1 );
		return sum;
	}
	return mix( mix( Cell( i ), Cell( i + ivec2( 1, 0 ) ), f.x ),
	            mix( Cell( i + ivec2( 0, 1 ) ), Cell( i + ivec2( 1, 1 ) ), f.x ), f.y );
}
)";

const char fillFragmentMain[] = R"(
const int INK = 0, FROST = 1, PLASMA = 2, BURN = 3, CELLS = 4, PIXEL = 5, DOTS = 6;

float Hash( vec2 p )
{
	return 0.5 + 0.5 * Lattice( ivec2( floor( p ) ) );
}

vec2 CellPoint( vec2 cell )
{
	return cell + 0.15 + 0.7 * vec2( Hash( cell ), Hash( cell + 113.0 ) );
}

// The cell of scattered points p is in: its point, and the distance from p to its border.
vec3 Voronoi( vec2 p )
{
	vec2 base = floor( p ), nearest = vec2( 0.0 );
	float best = 1e6, border = 1e6;
	for( int y = -1; y <= 1; ++y )
		for( int x = -1; x <= 1; ++x )
		{
			vec2 c = CellPoint( base + vec2( x, y ) );
			if( distance( c, p ) < best )
				best = distance( c, p ), nearest = c;
		}
	for( int y = -2; y <= 2; ++y )
		for( int x = -2; x <= 2; ++x )
		{
			vec2 c = CellPoint( base + vec2( x, y ) );
			if( distance( c, nearest ) > 1e-3 )
				border = min( border, dot( 0.5 * ( c + nearest ) - p, normalize( c - nearest ) ) );
		}
	return vec3( nearest, border );
}

// Arrival( c ) for every pixel of the same cell, unless c is in another part of the shape.
vec3 SharedArrival( vec2 c, vec3 own, float size )
{
	vec3 joint = Arrival( c );
	return abs( joint.x - own.x ) > 2.0 * size ? own : joint;
}

// The least of both, rounded where they are about equal.
float SmoothMin( float a, float b )
{
	float h = max( 0.4 - abs( a - b ), 0.0 ) / 0.4;
	return min( a, b ) - h * h * 0.1;
}

// With blob, how far from its middle a tentacle reaches, in pixels. age: since its middle was
// reached there, ahead of the end of the exploration by left. growth: pixels per unit of time.
float Girth( float age, float left, float exploration, float growth )
{
	float full  = max( radius * scale * ( 0.01 + 0.24 * blobThickness * blobThickness ), 1.0 );
	float taper = 0.35 * exploration;
	if( age < 0.0 )
		return age * max( full / taper, 1.0 );
	// They thicken as they go, so they thin out towards their tips. Once they have been everywhere
	// they grow at least at full speed, for the last ones to fill their surroundings too.
	return full * ( 1.0 - exp( -age / taper ) ) + growth * age + max( 1.0 - growth, 0.0 ) * max( age - left, 0.0 );
}

void main()
{
	if( levels.x <= 0.0 || levels.y >= 1.0 )
		discard;

	float patchSize = max( radius * scale, 4.0 );
	vec2 q          = pixel / patchSize;
	vec3 place      = Arrival( pixel );
	vec3 arrival    = place;// the same all over a cell, for the styles made of cells
	float roughness = 0.0;// -1 to 1: how early or late the front is here
	float reach     = 0.6 * organic;// how far that shifts the front, in patches
	float tail      = 0.0;// pixels behind the front before a place is wholly filled
	vec3 cell       = vec3( 0.0 );
	float size      = 1.0;// of the cells, in pixels
	if( style == INK )
	{
		// Feathered: the paper's grain pulls the ink out in fine veins.
		vec2 warp = vec2( Fractal( q * 1.5 ), Fractal( q * 1.5 + 41.7 ) );
		roughness = 0.45 * Fractal( q * 2.0 + warp ) + 0.55 * ( 1.0 - 2.0 * abs( Noise( q * 6.0 + warp * 3.0 ) ) );
		reach     = 0.45 * organic;
	}
	else if( style == FROST )
	{
		// Each crystal is a sheaf of needles of uneven lengths, in a direction of its own.
		size        = patchSize * 0.7;
		cell        = Voronoi( pixel / size );
		float angle = floor( Hash( cell.xy * 64.0 ) * 6.0 ) * 1.0471976 + 0.26;
		float s     = dot( pixel / size - cell.xy, vec2( -sin( angle ), cos( angle ) ) ) * 9.0;
		float along = dot( pixel / size - cell.xy, vec2( cos( angle ), sin( angle ) ) );
		s += abs( fract( along * 4.0 ) - 0.5 ) * 0.2;
		float needle = ( 1.0 - 2.0 * abs( fract( s ) - 0.5 ) ) * ( 0.4 + 0.6 * Hash( vec2( floor( s ), cell.x * 64.0 ) ) );
		roughness    = 1.0 - 2.0 * needle;
	}
	else if( style == PLASMA )
		roughness = 0.5 * Noise( q * 2.0 + seconds * 0.7 ) + 0.5 * ( 2.0 * abs( Noise( q * 4.0 - seconds * 0.9 ) ) - 1.0 );
	else if( style == BURN )
		roughness = 0.5 * Noise( q * 1.7 ) + 0.5 * Fractal( q * 5.0 );
	else if( style == CELLS )
	{
		size      = patchSize * 0.5;
		cell      = Voronoi( pixel / size );
		arrival   = SharedArrival( cell.xy * size, arrival, size );
		roughness = 2.0 * Hash( cell.xy * 64.0 ) - 1.0;
	}
	else if( style == PIXEL )
	{
		size      = max( patchSize * 0.3, 3.0 );
		cell.xy   = floor( pixel / size );
		arrival   = SharedArrival( ( cell.xy + 0.5 ) * size, arrival, size );
		roughness = 2.0 * Hash( cell.xy ) - 1.0;
	}
	else if( style == DOTS )
	{
		// A screen turned by 45 degrees.
		size      = max( patchSize * 0.25, 5.0 );
		mat2 turn = mat2( 0.70710678, 0.70710678, -0.70710678, 0.70710678 );
		cell.xy   = transpose( turn ) * ( floor( turn * pixel / size ) + 0.5 );
		arrival   = SharedArrival( cell.xy * size, arrival, size );
		roughness = Noise( cell.xy * size / patchSize * 1.3 );
		tail      = radius * 0.8;
	}

	// All in pixels travelled. The front starts before 0 and ends past the last arrival by as much
	// as the roughness, the softness and the tail can shift it, so that 0 is empty and 1 is full.
	// The fill level goes on past 1: what trails behind the front then passes the end of the shape.
	float swing  = min( reach * patchSize, 0.4 * travel );
	float blur   = 1.0 + softness * radius;
	float spill  = dispersion * 0.8 * radius;// the furthest it goes out of the shape
	float beyond = clamp( -arrival.z, 0.0, spill );
	float girth  = 1e6;
	float depth, spared;// how far behind the front, how far ahead of the drain
	if( blob )
	{
		// Tentacles explore the shape and thicken on the way, until it is full. Their
		// middle comes whole: the roughness only holds back what grows on their sides.
		float explore = 1.2 * veins.y + 1.0;
		float growth  = 1.2 * spreadSpeed;
		float reached = clamp( ( arrival.x - arrival.y ) / max( veins.x, 1e-3 ), 0.0, 1.0 ) * explore;
		float side    = clamp( arrival.y, 0.0, veins.y );
		side += swing * ( 1.0 + roughness ) * side / ( side + 0.5 * swing + 1.0 ) + beyond;
		// The last tentacle to start still has to fill all around it.
		float last  = veins.y + 2.0 * swing + blur + spill;
		float ahead = mix( -blur, explore + last + tail, levels.x );
		float drained = mix( -blur - tail, explore + last, levels.y );
		girth  = Girth( ahead - reached, explore - reached, explore, growth );
		depth  = girth - side;
		spared = side - Girth( drained - reached, explore - reached, explore, growth );
	}
	else
	{
		float when = clamp( arrival.x, 0.0, travel ) + swing * roughness + beyond;
		depth      = mix( -swing - blur, travel + swing + blur + spill + tail, levels.x ) - when;
		spared     = when - mix( -swing - blur - tail, travel + swing + blur + spill, levels.y );
	}
	bool drain   = levels.y > 0.0;
	float cover  = levels.x >= 1.0 ? 1.0 : smoothstep( -blur, blur, depth );
	if( drain )
		cover *= smoothstep( -blur, blur, spared );
	else
		spared = 1e6;
	float inner   = max( min( depth, spared ), 0.0 );// distance to the nearest of both fronts
	float rimSize = max( 0.12 * radius, 2.0 );
	float rim     = exp( -inner / rimSize );
	float heat    = exp( -inner / ( radius * 1.2 ) );
	// Half the slider already shows most of the texture.
	float strength = 1.0 - pow( 1.0 - relief, 3.0 );

	float body  = 1.0;// brightness
	float shine = 0.0;// towards white
	float tint  = 0.0;// towards the accent colour
	float solid = 0.0;// least opacity where the body is dark
	float dome  = 1.0;// Dots: 0 at the rim of a dot, 1 at its centre
	if( style == INK )
	{
		// Pigment pools in clouds, and gathers along the edge as it dries.
		float clouds = 0.5 + 0.5 * Fractal( q * 1.2 + 2.0 * Fractal( q * 0.8 + 9.2 ) );
		body         = mix( 1.0, clamp( 0.25 + 0.7 * clouds + 0.6 * rim, 0.0, 1.0 ), relief );
		// It has no accent of its own: its edge takes it to glow.
		tint = emissive * strength * rim;
	}
	else if( style == FROST )
	{
		// Facets, bright along the needles and the crystals' borders, with glints.
		float facet  = 0.25 + 0.35 * Hash( cell.xy * 64.0 + 9.0 );
		float ridge  = pow( 0.5 - 0.5 * roughness, 3.0 );
		float seam   = 1.0 - smoothstep( 0.0, 0.03, cell.z );
		vec2 speck   = floor( pixel / 3.0 );
		float glint  = step( 0.985, Hash( speck ) ) * pow( 0.5 + 0.5 * sin( seconds * 3.0 + 40.0 * Hash( speck + 71.0 ) ), 8.0 );
		body         = mix( 1.0, clamp( facet + 0.5 * ridge + 0.5 * seam + 0.6 * rim, 0.0, 1.0 ), strength );
		tint         = 0.6 * ridge * heat * strength;
		shine        = strength * clamp( glint + 0.5 * rim, 0.0, 1.0 );
	}
	else if( style == PLASMA )
	{
		// Filaments: where moving noise crosses zero.
		vec2 warp   = 0.7 * vec2( Noise( q * 1.5 + seconds * 0.4 ), Noise( q * 1.5 + 19.0 - seconds * 0.5 ) );
		float wide  = 1.0 - abs( Noise( q * 1.6 + warp + seconds * 0.15 ) );
		float fine  = 1.0 - abs( Noise( q * 3.7 - warp * 1.7 - seconds * 0.25 ) );
		float bolts = max( pow( wide, 14.0 ), 0.75 * pow( fine, 18.0 ) );
		float halo  = 0.35 * pow( wide, 4.0 );
		body        = mix( 1.0, clamp( 0.08 + halo + bolts + 0.8 * rim + 0.25 * heat, 0.0, 1.0 ), strength );
		tint        = strength * clamp( bolts + rim, 0.0, 1.0 );
		shine       = strength * 0.7 * clamp( pow( bolts, 3.0 ) + rim * rim, 0.0, 1.0 );
	}
	else if( style == BURN )
	{
		// An ember line, a charred band behind it, then the colour. Sparks fly ahead.
		float grain = 0.5 + 0.5 * Fractal( q * 7.0 );
		float ember = clamp( 1.3 * rim - 0.3 * grain, 0.0, 1.0 );
		float chars = heat * smoothstep( 0.0, 3.0 * rimSize, inner );
		float cooling = smoothstep( 0.5, 0.8, grain ) * chars * ( 0.6 + 0.4 * Noise( q * 3.0 + seconds * 2.0 ) );
		body          = mix( 1.0, clamp( max( 1.0 - 1.25 * heat, max( ember, cooling ) ), 0.03, 1.0 ), strength );
		tint          = strength * max( ember, cooling );
		shine         = strength * 0.7 * ember * ember;
		solid         = 1.0;
		float beyond  = drain && spared < 0.0 ? -spared : -depth;
		if( beyond > 0.0 && beyond < 0.9 * radius )
		{
			float across = max( 0.09 * patchSize, 4.0 );
			float turn   = seconds * 1.5 + 10.0 * Hash( floor( pixel / across ) + 5.0 );
			vec2 id      = floor( pixel / across ) + 31.0 * floor( turn );
			vec2 at      = 0.25 + 0.5 * vec2( Hash( id ), Hash( id + 57.0 ) );
			float spark  = step( 0.8 + 0.2 * beyond / ( 0.9 * radius ), Hash( id + 23.0 ) ) * ( 1.0 - fract( turn ) );
			spark *= 1.0 - smoothstep( 0.08, 0.22, distance( fract( pixel / across ), at ) );
			if( spark > cover )
				cover = spark, body = 1.0, tint = 1.0, shine = 0.4;
		}
	}
	else if( style == CELLS )
	{
		// Each cell flashes as it lights, then settles at its own brightness.
		float shade = 0.35 + 0.65 * Hash( cell.xy * 64.0 + 37.0 );
		float seam  = smoothstep( 1.0, 2.5, cell.z * size );
		float flash = exp( -inner / ( 0.5 * radius ) );
		body        = mix( 1.0, max( shade, flash ) * seam, strength );
		tint        = strength * flash;
	}
	else if( style == PIXEL )
	{
		float tick  = floor( beats * 4.0 );
		float shade = 0.6 + 0.4 * Hash( cell.xy + 37.0 );
		if( Hash( cell.xy + 17.0 * tick ) > 0.96 )
			shade = 1.0, tint = strength;
		vec2 gap = abs( fract( pixel / size ) - 0.5 ) * size;
		body     = mix( 1.0, shade * ( 1.0 - step( 0.5 * size - 0.5, max( gap.x, gap.y ) ) ), strength );
		tint     = max( tint, strength * rim );
		// A few blocks blink ahead of the front.
		if( cover < 0.5 && depth < 0.0 && depth > -0.8 * radius && Hash( cell.xy + 29.0 * tick + 3.0 ) > 0.85 )
			cover = 1.0, body = 0.8, tint = 1.0;
	}
	else if( style == DOTS )
	{
		// Dots grow until they merge, and with relief shrink back a little in slow waves.
		float grown = clamp( min( depth, spared ) / tail, 0.0, 1.0 );
		float wave  = 0.5 + 0.5 * Noise( cell.xy * size / patchSize * 0.9 + vec2( seconds * 0.4, -seconds * 0.3 ) );
		float r     = grown * mix( 0.75, 0.3 + 0.28 * wave, strength );
		float d     = distance( cell.xy, pixel / size );
		cover       = clamp( ( r - d ) * size + 0.5, 0.0, 1.0 ) * step( 1e-3, grown );
		dome        = 1.0 - d / max( r, 1e-3 );
		tint        = strength * ( 1.0 - grown );
	}

	// How far the liquid's outer edge is: that of the shape, or further out by an uneven spill that
	// comes loose in drops. The same in units of the rounded border that Extrude gives it.
	bool tiled   = style >= CELLS;
	float bevel  = max( extrude * 0.8 * radius, 2.0 );
	float edge   = place.z;
	float border = edge / bevel;
	float within = 1.0;// 0 out of the liquid's outer edge
	if( spill > 0.0 )
	{
		vec2 at     = tiled ? cell.xy * 3.7 : q;
		float ragged = 0.42 + 0.9 * Fractal( at * 1.6 + 53.0 ) + 0.35 * Noise( at * 5.0 + 21.0 );
		edge        = min( arrival.z + spill * clamp( ragged, 0.04, 1.0 ), place.z + spill );
		border      = edge / bevel;
		if( !tiled && edge < 0.0 )
		{
			float across = max( 0.22 * spill, 5.0 );
			for( int y = -1; y <= 1; ++y )
				for( int x = -1; x <= 1; ++x )
				{
					vec2 id   = floor( pixel / across ) + vec2( x, y );
					float far = clamp( -place.z / spill, 0.0, 1.0 );
					float r   = across * ( 0.15 + 0.55 * Hash( id + 71.0 ) ) * ( 1.0 - far ) * step( 0.45, Hash( id + 7.0 ) );
					if( r < 1.5 )
						continue;
					float d   = r - distance( pixel / across, CellPoint( id ) ) * across;
					edge      = max( edge, d );
					border    = max( border, d / clamp( r, 1.0, bevel ) );
				}
		}
		within = clamp( edge + 0.5, 0.0, 1.0 );
		cover *= within;
	}
	float opaque = solid * strength;
	if( extrude > 0.0 )
	{
		// A quarter of a circle from every edge up to a flat top, lit from the top left.
		float t = tiled ? 1.0 : border;
		if( thickness > 0.0 )
		{
			float band = thickness * ( 1.0 + 0.4 * organic * roughness );
			t          = min( place.y, band - place.y ) / min( bevel, 0.5 * band );
		}
		if( style == CELLS )
			t = min( t, cell.z * size / min( bevel, 0.35 * size ) );
		else if( style == PIXEL )
		{
			vec2 off = abs( fract( pixel / size ) - 0.5 ) * size;
			t        = min( t, ( 0.5 * size - max( off.x, off.y ) ) / min( bevel, 0.35 * size ) );
		}
		else if( style == DOTS )
			t = min( t, dome );
		else
			t = SmoothMin( t, min( depth / clamp( girth, 1.0, bevel ), spared / bevel ) );
		vec2 slope  = vec2( dFdx( t ), dFdy( t ) );
		float flank = clamp( 1.0 - t, 0.0, 1.0 );
		// Where two tentacles meet it may jump: that is no slope.
		flank *= 1.0 - smoothstep( 0.15, 0.4, length( slope ) );
		vec3 normal = vec3( -slope / max( length( slope ), 1e-6 ) * flank, sqrt( 1.0 - flank * flank ) );
		vec3 light  = normalize( vec3( -0.5, 0.65, 0.75 ) );
		float lit   = max( dot( normal, light ), 0.0 ) / light.z;
		float glint = pow( max( dot( normal, normalize( light + vec3( 0.0, 0.0, 1.0 ) ) ), 0.0 ), 50.0 );
		float volume = 1.0 - pow( 1.0 - extrude, 4.0 );
		body *= mix( 1.0, min( 0.15 + 0.85 * lit, 1.0 ), volume );
		shine *= mix( 1.0, min( lit, 1.0 ), volume );
		shine  = max( shine, 0.85 * volume * glint );
		// Its dark side hides what is under it.
		opaque = max( opaque, volume );
	}

	if( thickness > 0.0 )
		// Its inner edge is as uneven as the front.
	{
		float band = clamp( thickness * ( 1.0 + 0.4 * organic * roughness ) - place.y + 0.5, 0.0, 1.0 );
		within *= band;
		cover *= band;
	}
	// The accent's own light: no relief darkens it, it burns white where it is strongest, and it
	// shines a little ahead of the front.
	float glow  = emissive * clamp( tint, 0.0, 1.0 );
	float ahead = max( -depth, -spared );
	float halo  = 0.0;
	if( emissive > 0.0 && !tiled && ( levels.x < 1.0 || drain ) && ahead > 0.0 )
	{
		// It comes and goes with the liquid.
		float lasting = drain ? smoothstep( 0.0, 0.05, levels.y ) * ( 1.0 - smoothstep( 0.95, 1.0, levels.y ) ) : smoothstep( 0.0, 0.05, levels.x );
		halo          = 0.6 * emissive * strength * lasting * within * exp( -ahead / ( 0.18 * radius ) );
	}
	if( cover <= 0.0 && halo <= 0.0 )
		discard;
	vec3 rgb    = mix( mix( color.rgb, accent, clamp( tint, 0.0, 1.0 ) ), vec3( 1.0 ), clamp( shine, 0.0, 1.0 ) );
	float value = max( body, clamp( shine, 0.0, 1.0 ) );
	vec3 light  = rgb * value + 1.6 * glow * accent;
	light += 0.5 * glow * glow * max( 1.6 * glow - 0.6, 0.0 );
	light       = min( light, vec3( 1.0 ) );
	float alpha = max( max( value, opaque ), max( light.r, max( light.g, light.b ) ) * step( 1e-3, glow ) );
	fragColor   = ( vec4( light, alpha ) * cover + vec4( accent, 1.0 ) * halo * ( 1.0 - cover ) ) * color.a;
}
)";

}//End anonymous namespace

SliceFill::SliceFill()
{
	SetFragmentShader( unusedFragmentShader );

	AddSliceParams();
	// Names become shader uniforms, so the spaced versions are display names only.
	AddParam( mode = ParamOption::Create( "Mode", { { "Each Slice", (float)MODE_EACH }, { "Merge", (float)MODE_MERGE } } ) );
	AddParam( Param::Create( "OriginX", 0.5f ) );
	SetParamDisplayName( (unsigned int)params.size() - 1, "Origin X", false );
	AddParam( Param::Create( "OriginY", 0.5f ) );
	SetParamDisplayName( (unsigned int)params.size() - 1, "Origin Y", false );
	AddParam( outline = ParamBool::Create( "Outline", false ) );
	AddParam( ParamRange::Create( "Thickness", 12.0f, { 1.0f, 200.0f } ) );// in pixels of the layer
	AddParam( animation = ParamOption::Create( "Animation", { { "Manual", (float)ANIMATION_MANUAL }, { "Fill", (float)ANIMATION_FILL }, { "Fill + Drain", (float)ANIMATION_FILL_DRAIN } }, ANIMATION_FILL_DRAIN ) );
	AddParam( ParamRange::Create( "Fill", 1.0f, { 0.0f, 1.0f } ) );
	AddParam( invert = ParamBool::Create( "Invert", false ) );
	AddParam( cycleBeats = ParamOption::Create( "CycleBeats", { { "1", 1.0f }, { "2", 2.0f }, { "4", 4.0f }, { "8", 8.0f }, { "16", 16.0f }, { "32", 32.0f } }, 3 ) );
	SetParamDisplayName( (unsigned int)params.size() - 1, "Cycle Beats", false );
	AddParam( ParamRange::Create( "Duration", 0.5f, { 0.0f, 1.0f } ) );
	AddParam( style = ParamOption::Create( "Style", { { "Ink", 0.0f }, { "Frost", 1.0f }, { "Plasma", 2.0f }, { "Burn", 3.0f }, { "Cells", 4.0f }, { "Pixel", 5.0f }, { "Dots", 6.0f } } ) );
	AddParam( ParamRange::Create( "Organic", 0.5f, { 0.0f, 1.0f } ) );
	AddParam( ParamRange::Create( "Scale", 1.0f, { 0.2f, 4.0f } ) );
	AddParam( ParamRange::Create( "Softness", 0.0f, { 0.0f, 1.0f } ) );
	AddParam( ParamRange::Create( "Relief", 0.5f, { 0.0f, 1.0f } ) );
	AddHueColorParam( "Color" );
	// The styles' second colour, orange. Its alpha is not used, but Resolume groups the four.
	AddParam( Param::Create( "Accent", FF_TYPE_HUE, 0.06f ) );
	AddParam( Param::Create( "Accent_saturation", FF_TYPE_SATURATION, 1.0f ) );
	AddParam( Param::Create( "Accent_brightness", FF_TYPE_BRIGHTNESS, 1.0f ) );
	AddParam( Param::Create( "Accent_alpha", FF_TYPE_ALPHA, 1.0f ) );
	// Added in 1.1: after the others, which keep their place.
	AddParam( spread = ParamOption::Create( "Spread", { { "Flow", (float)SPREAD_FLOW }, { "Blob", (float)SPREAD_BLOB } } ) );
	AddParam( ParamRange::Create( "BlobThickness", 0.8f, { 0.0f, 1.0f } ) );
	SetParamDisplayName( (unsigned int)params.size() - 1, "Blob Thickness", false );
	AddParam( ParamRange::Create( "SpreadSpeed", 0.5f, { 0.0f, 1.0f } ) );
	SetParamDisplayName( (unsigned int)params.size() - 1, "Spread Speed", false );
	AddParam( ParamRange::Create( "Dispersion", 0.0f, { 0.0f, 1.0f } ) );
	AddParam( ParamRange::Create( "Extrude", 0.0f, { 0.0f, 1.0f } ) );
	AddParam( ParamRange::Create( "Emissive", 0.0f, { 0.0f, 1.0f } ) );
}

FFResult SliceFill::Init()
{
	std::string fragment = std::string( fillFragmentHeader ) + fillFragmentMain;
	if( !fillShader.Compile( fillVertexShader, fragment.c_str() ) )
		return FF_FAIL;
	return FF_SUCCESS;
}

void SliceFill::Update()
{
	bool changed  = UpdateSelection().changed;
	float modeNow = mode->GetRealValue();
	float x       = GetParam( "OriginX" )->GetValue();
	float y       = GetParam( "OriginY" )->GetValue();
	float organic = GetParam( "Organic" )->GetValue();
	float scale   = GetParam( "Scale" )->GetValue();
	float way     = spread->GetRealValue();
	bool line     = outline->GetValue() > 0.5f;

	bool surround = surrounded || GetParam( "Dispersion" )->GetValue() > 0.0f || GetParam( "Extrude" )->GetValue() > 0.0f;

	bool collect = changed || line != builtOutline || modeNow != builtMode || currentViewport.width != builtWidth || currentViewport.height != builtHeight;
	bool pour    = collect || x != builtX || y != builtY || organic != builtOrganic || scale != builtScale || way != builtSpread || surround != surrounded;
	builtWidth   = currentViewport.width;
	builtHeight  = currentViewport.height;
	builtMode    = modeNow;
	builtX       = x;
	builtY       = y;
	builtOrganic = organic;
	builtScale   = scale;
	builtSpread  = way;
	surrounded   = surround;
	builtOutline = line;
	if( collect )
		CollectPools();
	if( pour )
		PourPools();
}

void SliceFill::CollectPools()
{
	pools.clear();
	const float size[ 2 ] = { (float)builtWidth, (float)builtHeight };
	auto InPixels         = [ & ]( const std::vector< float >& points ) {
		std::vector< float > pixels( points );
		for( size_t i = 0; i < pixels.size(); ++i )
			pixels[ i ] *= size[ i % 2 ];
		return pixels;
	};
	// The same area is often on several screens: it is filled once.
	std::set< std::vector< int > > known;
	for( const PresetScreen& screen : preset.screens )
	{
		for( const PresetSlice& slice : screen.slices )
		{
			if( slice.contours.empty() )
				continue;
			Pool pool;
			std::vector< int > key;
			for( const std::vector< float >& contour : slice.contours )
			{
				std::vector< float > ring = InPixels( contour );
				for( float v : ring )
					key.push_back( (int)std::lround( v ) );
				for( size_t i = 0, j = ring.size() - 2; i + 1 < ring.size(); j = i, i += 2 )
					pool.edges.insert( pool.edges.end(), { ring[ j ], ring[ j + 1 ], ring[ i ], ring[ i + 1 ] } );
			}
			if( !known.insert( key ).second )
				continue;
			pool.triangles = InPixels( slice.triangles );
			pool.bridge    = slice.group || builtMode == (float)MODE_MERGE ? NEIGHBOUR_GAP : 0.0f;
			if( builtMode == (float)MODE_MERGE && !pools.empty() )
			{
				Pool& all = pools.front();
				all.triangles.insert( all.triangles.end(), pool.triangles.begin(), pool.triangles.end() );
				all.edges.insert( all.edges.end(), pool.edges.begin(), pool.edges.end() );
				continue;
			}
			pools.push_back( std::move( pool ) );
		}
	}

	float area = 0.0f;
	for( Pool& pool : pools )
	{
		pool.low  = { 1e30f, 1e30f };
		pool.high = { -1e30f, -1e30f };
		for( size_t i = 0; i + 1 < pool.triangles.size(); i += 2 )
		{
			pool.low  = { std::min( pool.low.x, pool.triangles[ i ] ), std::min( pool.low.y, pool.triangles[ i + 1 ] ) };
			pool.high = { std::max( pool.high.x, pool.triangles[ i ] ), std::max( pool.high.y, pool.triangles[ i + 1 ] ) };
		}
		area += ( pool.high.x - pool.low.x ) * ( pool.high.y - pool.low.y );
	}
	float cell = std::max( std::sqrt( area / CELL_BUDGET ), 1.0f );
	for( Pool& pool : pools )
	{
		pool.grid = flood::Rasterise( pool.triangles, cell, pool.bridge );
		if( builtOutline )
			flood::KeepOutline( pool.grid, pool.triangles, pool.edges, pool.bridge );
	}
}

void SliceFill::PourPools()
{
	if( arrivalTexture != 0 )
		glDeleteTextures( 1, &arrivalTexture );
	arrivalTexture = 0;
	vertexCount    = 0;
	marginCount    = 0;
	if( pools.empty() )
		return;

	Point origin{ builtX * (float)builtWidth, builtY * (float)builtHeight };
	std::vector< float > texels, vertices, margins;
	for( Pool& pool : pools )
	{
		// Each Slice: the origin is a place in the slice's own bounding box.
		Point source = builtMode == (float)MODE_MERGE ? origin
		                                              : Point{ pool.low.x + builtX * ( pool.high.x - pool.low.x ), pool.low.y + builtY * ( pool.high.y - pool.low.y ) };
		flood::Pour( pool.grid, source, builtOrganic, builtScale, builtSpread == (float)SPREAD_BLOB );
		flood::Grid around;
		if( surrounded )
			around = flood::Surround( pool.grid, pool.triangles, pool.edges, pool.bridge, LARGEST_SPILL * pool.grid.radius,
			                          Point{ 0.0f, 0.0f }, Point{ (float)builtWidth, (float)builtHeight } );
		const flood::Grid& wide = surrounded ? around : pool.grid;
		float firstTexel = (float)( texels.size() / 4 );
		for( size_t i = 0; i < wide.arrival.size(); ++i )
			texels.insert( texels.end(), { wide.arrival[ i ], builtOutline ? wide.distance[ i ] : wide.lag.empty() ? 0.0f : wide.lag[ i ],
			                               surrounded ? wide.border[ i ] : 0.0f, 0.0f } );
		auto Vertex = [ & ]( std::vector< float >& to, float x, float y ) {
			to.insert( to.end(), { x, y, wide.x0, wide.y0, firstTexel, (float)wide.cols, (float)wide.rows, wide.cell,
			                       wide.length, wide.radius, wide.exploring, wide.longestLag } );
		};
		for( size_t i = 0; i + 1 < pool.triangles.size(); i += 2 )
			Vertex( vertices, pool.triangles[ i ], pool.triangles[ i + 1 ] );
		float x1 = wide.x0 + (float)wide.cols * wide.cell, y1 = wide.y0 + (float)wide.rows * wide.cell;
		for( Point p : { Point{ wide.x0, wide.y0 }, Point{ x1, wide.y0 }, Point{ x1, y1 }, Point{ wide.x0, wide.y0 }, Point{ x1, y1 }, Point{ wide.x0, y1 } } )
			Vertex( margins, p.x, p.y );
	}
	int rows = (int)( ( texels.size() / 4 + TEXELS_PER_ROW - 1 ) / TEXELS_PER_ROW );
	texels.resize( (size_t)rows * TEXELS_PER_ROW * 4, 0.0f );
	glGenTextures( 1, &arrivalTexture );
	{
		Scoped2DTextureBinding textureBinding( arrivalTexture );
		// texelFetch only, but the texture must still be complete: no mipmaps.
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
		glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA32F, TEXELS_PER_ROW, rows, 0, GL_RGBA, GL_FLOAT, texels.data() );
	}

	vertexCount = (GLsizei)( vertices.size() / VERTEX_FLOATS );
	marginCount = (GLsizei)( margins.size() / VERTEX_FLOATS );
	vertices.insert( vertices.end(), margins.begin(), margins.end() );
	if( vao == 0 )
	{
		glGenVertexArrays( 1, &vao );
		glGenBuffers( 1, &vbo );
	}
	ScopedVAOBinding vaoBinding( vao );
	ScopedVBOBinding vboBinding( vbo );
	glBufferData( GL_ARRAY_BUFFER, vertices.size() * sizeof( float ), vertices.data(), GL_DYNAMIC_DRAW );
	const int sizes[] = { 2, 3, 3, 4 };
	size_t offset     = 0;
	for( GLuint i = 0; i < 4; ++i )
	{
		glEnableVertexAttribArray( i );
		glVertexAttribPointer( i, sizes[ i ], GL_FLOAT, GL_FALSE, VERTEX_FLOATS * sizeof( float ), (const void*)( offset * sizeof( float ) ) );
		offset += sizes[ i ];
	}
}

double SliceFill::CountBeats()
{
	// barPhase runs 0 -> 1 over each bar of 4 beats: a big drop means a new bar.
	if( barPhase + 0.5f < lastBarPhase )
		bars += 1.0;
	lastBarPhase = barPhase;
	return ( bars + barPhase ) * 4.0;
}

FFResult SliceFill::Render( ProcessOpenGLStruct* )
{
	double beats   = CountBeats();
	double cycles  = beats / cycleBeats->GetRealValue();
	float phase    = (float)( cycles - std::floor( cycles ) );
	float duration = std::max( GetParam( "Duration" )->GetValue(), 0.01f );
	// Past 1 once full, so that what trails behind the front runs out of the shape.
	float filled = phase / duration, drained = 0.0f;
	if( animation->GetRealValue() == (float)ANIMATION_MANUAL )
	{
		filled   = GetParam( "Fill" )->GetValue();
		fullTime = filled >= 1.0f ? fullTime + deltaTime : 0.0f;
		filled += 0.5f * fullTime;
	}
	else if( animation->GetRealValue() == (float)ANIMATION_FILL_DRAIN )
		drained = std::clamp( ( phase - ( 1.0f - duration ) ) / duration, 0.0f, 1.0f );

	glClearColor( 0.0f, 0.0f, 0.0f, 0.0f );
	glClear( GL_COLOR_BUFFER_BIT );
	if( vertexCount == 0 )
		return FF_SUCCESS;

	auto Rgb = [ & ]( const std::string& name, float* rgb ) {
		float hue = GetParam( name )->GetValue();
		HSVtoRGB( hue == 1.0f ? 0.0f : hue, GetParam( name + "_saturation" )->GetValue(), GetParam( name + "_brightness" )->GetValue(), rgb[ 0 ], rgb[ 1 ], rgb[ 2 ] );
	};
	float rgb[ 3 ], accent[ 3 ];
	Rgb( "Color", rgb );
	Rgb( "Accent", accent );

	float spill     = GetParam( "Dispersion" )->GetValue();
	GLsizei toDraw  = vertexCount + ( spill > 0.0f ? marginCount : 0 );
	ScopedShaderBinding shaderBinding( fillShader.GetGLID() );
	ScopedSamplerActivation activateSampler0( 0 );
	Scoped2DTextureBinding arrivalBinding( arrivalTexture );
	fillShader.Set( "arrivals", 0 );
	fillShader.Set( "resolution", (float)builtWidth, (float)builtHeight );
	fillShader.Set( "color", rgb[ 0 ], rgb[ 1 ], rgb[ 2 ], GetParam( "Color_alpha" )->GetValue() );
	fillShader.Set( "organic", builtOrganic );
	fillShader.Set( "scale", builtScale );
	fillShader.Set( "blob", builtSpread == (float)SPREAD_BLOB && !builtOutline ? 1 : 0 );
	fillShader.Set( "thickness", builtOutline ? GetParam( "Thickness" )->GetValue() : 0.0f );
	fillShader.Set( "blobThickness", GetParam( "BlobThickness" )->GetValue() );
	fillShader.Set( "spreadSpeed", GetParam( "SpreadSpeed" )->GetValue() );
	fillShader.Set( "dispersion", spill );
	fillShader.Set( "extrude", GetParam( "Extrude" )->GetValue() );
	fillShader.Set( "emissive", GetParam( "Emissive" )->GetValue() );
	fillShader.Set( "softness", GetParam( "Softness" )->GetValue() );
	fillShader.Set( "relief", GetParam( "Relief" )->GetValue() );
	fillShader.Set( "seconds", timeNow );
	// Wrapped to keep its precision.
	fillShader.Set( "beats", (float)std::fmod( beats, 5120.0 ) );
	fillShader.Set( "accent", accent[ 0 ], accent[ 1 ], accent[ 2 ] );
	fillShader.Set( "style", (int)style->GetRealValue() );

	// Overlapping slices keep the brightest instead of adding up.
	glEnable( GL_BLEND );
	glBlendEquation( GL_MAX );
	ScopedVAOBinding vaoBinding( vao );
	if( invert->GetValue() > 0.5f )
	{
		// What is left: full slices drained by the first front, then filled again by the second.
		// Only after such a refill does something still trail behind its front.
		bool refilled = animation->GetRealValue() == (float)ANIMATION_FILL_DRAIN;
		fillShader.Set( "levels", refilled ? 1.0f + phase / duration : 100.0f, std::min( filled, 1.0f ) );
		glDrawArrays( GL_TRIANGLES, 0, toDraw );
		filled  = drained;
		drained = 0.0f;
	}
	fillShader.Set( "levels", filled, drained );
	glDrawArrays( GL_TRIANGLES, 0, toDraw );
	glBlendEquation( GL_FUNC_ADD );
	glDisable( GL_BLEND );
	return FF_SUCCESS;
}

void SliceFill::Clean()
{
	Release();
	pools.clear();
	ClearPreset();
	// A new context has nothing uploaded: build again.
	builtMode= -1.0f;
	fillShader.FreeGLResources();
}

void SliceFill::Release()
{
	if( arrivalTexture != 0 )
		glDeleteTextures( 1, &arrivalTexture );
	if( vbo != 0 )
		glDeleteBuffers( 1, &vbo );
	if( vao != 0 )
		glDeleteVertexArrays( 1, &vao );
	arrivalTexture = vbo = vao = 0;
	vertexCount                = 0;
}

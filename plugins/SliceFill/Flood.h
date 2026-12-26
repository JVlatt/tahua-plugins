#pragma once
#include <vector>

// How a liquid poured at one point spreads through a shape.
namespace flood
{
struct Point
{
	float x, y;
};

// A grid over a shape, in pixels of the layer. Cells the shape covers, even partly, are inside.
struct Grid
{
	float x0 = 0.0f, y0 = 0.0f;// low corner
	float cell = 1.0f;         // size of a cell
	int cols = 0, rows = 0;
	std::vector< char > inside;
	std::vector< float > arrival;// set by Pour(): when the liquid reaches the centre of each cell
	float length = 1.0f;         // the last arrival inside; about the pixels the liquid travelled
	float radius = 1.0f;         // of the largest circle inside the shape
	// Set by KeepOutline(), for each cell:
	std::vector< float > distance;// to the outline, in pixels, negative outside
	std::vector< Point > foot;    // nearest point of the outline
};

// triangles: x, y per vertex, in pixels. bridge: gaps up to about this wide, in pixels, are closed.
Grid Rasterise( const std::vector< float >& triangles, float cell, float bridge );

// Makes the liquid run along the outline of the shape only. edges: a x, y, b x, y each, in pixels.
// bridge, as given to Rasterise(): edges with the shape on both sides, across a gap up to that wide,
// are borders between merged slices and are left out.
void KeepOutline( Grid& grid, const std::vector< float >& triangles, const std::vector< float >& edges, float bridge );

// Fills arrival, length and radius. The liquid starts from source, or from the inside
// cells around it if it is in the void, and stays inside; it leaps over the void to the parts it cannot reach otherwise, nearest first.
// organic, 0 to 1: how uneven its speed is, and how much the walls hold it back.
// scale: size of the uneven patches, 1 for patches that suit the width of the shape.
void Pour( Grid& grid, Point source, float organic, float scale );

}//End namespace flood

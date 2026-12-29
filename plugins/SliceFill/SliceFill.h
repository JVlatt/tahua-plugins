#pragma once
#include <SliceEffect.h>
#include "Flood.h"

class SliceFill : public SliceEffect
{
public:
	SliceFill();

	FFResult Init() override;
	void Update() override;
	FFResult Render( ProcessOpenGLStruct* inputTextures ) override;
	void Clean() override;

private:
	// A shape filled in one go: a slice, or all of them merged.
	struct Pool
	{
		std::vector< float > triangles;// x, y per vertex, in pixels of the layer
		std::vector< float > edges;    // of the outline: a x, y, b x, y each, in pixels of the layer
		flood::Point low, high;        // bounding box
		float bridge = 0.0f;           // gaps up to this wide are closed, in pixels: between merged slices
		flood::Grid grid;
	};

	// Reads the selected slices into pools.
	void CollectPools();
	// Computes how the liquid spreads in each pool, then uploads it with the vertices.
	void PourPools();
	void Release();
	// Beats of Resolume's tempo since the plugin started.
	double CountBeats();

	ffglex::FFGLShader fillShader;
	GLuint vao            = 0;
	GLuint vbo            = 0;
	GLuint arrivalTexture = 0;// of every pool, one texel per cell: arrival, distance to the outline or lag, distance to the edge
	GLsizei vertexCount   = 0;// of the shapes; then come the same number of rectangles as pools, with their margin
	GLsizei marginCount   = 0;

	std::vector< Pool > pools;
	// What the pools were built with.
	unsigned int builtWidth = 0, builtHeight = 0;
	float builtMode = -1.0f, builtX = -1.0f, builtY = -1.0f, builtOrganic = -1.0f, builtScale = -1.0f, builtSpread = -1.0f;
	bool builtOutline = false;
	bool surrounded   = false;// whether Dispersion or Extrude has been used: they need more, computed from then on

	std::shared_ptr< ffglqs::ParamOption > mode;
	std::shared_ptr< ffglqs::ParamBool > outline;
	std::shared_ptr< ffglqs::ParamOption > animation;
	std::shared_ptr< ffglqs::ParamBool > invert;
	std::shared_ptr< ffglqs::ParamOption > cycleBeats;
	std::shared_ptr< ffglqs::ParamOption > style;
	std::shared_ptr< ffglqs::ParamOption > spread;
	float fullTime     = 0.0f;// Manual: seconds since Fill reached 1.
	double bars        = 0.0;// Bars seen since the plugin started, counted on each barPhase wrap.
	float lastBarPhase = 0.0f;
};

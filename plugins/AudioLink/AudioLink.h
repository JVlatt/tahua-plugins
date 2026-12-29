#pragma once
#include <memory>
#include <TahuaPlugin.h>
#include "Engine.h"

// Pass-through effect: listens to an audio device, detects kicks / tempo / breakdowns and
// drives other Resolume parameters over OSC. The tuning happens in an external editor window.
class AudioLink : public ffglqs::Effect
{
public:
	AudioLink();
	~AudioLink();

	void Update() override;

private:
	std::shared_ptr< audiolink::Engine > engine = std::make_shared< audiolink::Engine >();

	std::shared_ptr< ffglqs::ParamTrigger > editor;
	std::shared_ptr< ffglqs::ParamOption > preset;
	std::shared_ptr< ffglqs::ParamRange > sensitivity;
	std::shared_ptr< ffglqs::ParamRange > intensity;
	std::shared_ptr< ffglqs::ParamBool > autoScenes;
	std::shared_ptr< ffglqs::ParamTrigger > forceDrop;
	std::shared_ptr< ffglqs::ParamTrigger > forceBreakdown;
	std::shared_ptr< ffglqs::ParamTrigger > tap;
	std::shared_ptr< ffglqs::ParamBool > freeze;
	std::shared_ptr< ffglqs::ParamBool > bypass;
	std::shared_ptr< ffglqs::ParamBool > record;

	int loadedSlot    = -1;
	bool wasRecording = false;
	double lastLog    = 0.0;
};

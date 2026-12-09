/*
 * Parameter serialisation example
 *
 * This file contains two plug-ins that demonstrate the serialiseParameters()
 * and deserialiseParameters() factory callbacks, which were added in API
 * version 17, together with the _NT_slot::serialiseParameter() and
 * _NT_slot::deserialiseParameter() methods that go with them.
 *
 * Background
 * ----------
 *
 * When a preset is saved, each algorithm's parameter values are written into
 * the algorithm's JSON object as a member called "parameters". By default this
 * is a flat array, with one value per parameter, in parameter order:
 *
 *		"parameters": [ 0, 1, 13, 0, 50, 0 ],
 *
 * Each value is usually just a number, but if the parameter has a mapping
 * (CV, MIDI, or I2C) it is an object holding the value and the mapping.
 * You never need to deal with that yourself:
 *
 *	- _NT_slot::serialiseParameter() writes one complete parameter value, and
 *	- _NT_slot::deserialiseParameter() reads one complete parameter value,
 *
 * so the plug-in only decides how the values are arranged.
 *
 * Why would you want to change the arrangement? The flat array identifies
 * each parameter purely by its position. That is fine for a fixed set of
 * parameters, but it becomes fragile when the parameter count depends on a
 * specification (such as a number of channels), because any parameter you
 * add in a later version of the plug-in shifts the position of everything
 * after it, and old presets then load the wrong values into the wrong
 * parameters.
 *
 * The built-in multi-channel algorithms solve this by saving their parameters
 * as an array of arrays: one array for the parameters that are common to the
 * whole algorithm, followed by one array per channel:
 *
 *		"parameters": [
 *			[ 0, 1, 13, 0, 0 ],		// common parameters
 *			[ 50, 0 ],				// channel 1
 *			[ 75, 1 ],				// channel 2
 *		],
 *
 * Now a new common parameter can be appended to the first array, and a new
 * per-channel parameter can be appended to each channel's array, without
 * disturbing anything else. When an older preset is loaded, the arrays are
 * simply shorter, and the new parameters keep their default values.
 *
 * The second plug-in in this file uses exactly that layout.
 *
 * Rules for the callbacks
 * -----------------------
 *
 *	- The host writes the "parameters" member name, and opens and closes the
 *	  outer array, around the call to serialiseParameters(). So your callback
 *	  writes the *contents* of the outer array.
 *
 *	- deserialiseParameters() is called with the parser positioned *at* the
 *	  outer array, so your callback starts with parse.beginArray(). It must
 *	  read the whole array, through to the final parse.more() that returns
 *	  false, so that the host can carry on parsing after it.
 *
 *	- The callbacks are responsible for *all* of the algorithm's parameters,
 *	  including the ones that the system adds before the plug-in's own (such
 *	  as Bypass). The _NT_slot methods use the system's parameter numbering,
 *	  in which the plug-in's parameter p is number p + NT_parameterOffset().
 *
 *	- _NT_slot::serialiseParameter() and _NT_slot::deserialiseParameter() may
 *	  only be called from within these two callbacks.
 *
 *	- If you add these callbacks to a plug-in that has already been released,
 *	  presets saved by the old version will contain the default flat array,
 *	  and you should still be able to load them. The second plug-in shows one
 *	  way to do this.
 */

#include <math.h>
#include <string.h>
#include <new>
#include <distingnt/api.h>
#include <distingnt/slot.h>
#include <distingnt/serialisation.h>

/*
 * Both plug-ins need to get hold of their own slot, since that is where the
 * parameter serialisation methods live. NT_algorithmIndex() tells us which
 * slot we are in, and NT_getSlot() fills in an _NT_slot for that slot.
 */
_NT_DRAM_SECTION
static bool	getOwnSlot( _NT_algorithm* self, _NT_slot& slot )
{
	int32_t index = NT_algorithmIndex( self );
	if ( index < 0 )
		return false;
	return NT_getSlot( slot, index );
}

static char const * const enumStringsOffOn[] = {
	"Off",
	"On",
};

/*
 * Plug-in 1: a single-channel gain with mute.
 *
 * This plug-in's serialiseParameters() and deserialiseParameters() callbacks
 * recreate the default behaviour exactly: a flat array of every parameter
 * value, in order. Presets saved by this plug-in are therefore identical to
 * those that it would save without the callbacks.
 *
 * On its own that achieves nothing, of course, but it shows the minimum that
 * the callbacks need to do, and it's a useful starting point if you want to
 * change the layout in some way.
 */
namespace single
{

enum
{
	kParamInput,
	kParamOutput,
	kParamOutputMode,
	kParamGain,
	kParamMute,
};

static const _NT_parameter	parameters[] = {
	NT_PARAMETER_AUDIO_INPUT( "Input", 1, 1 )
	NT_PARAMETER_AUDIO_OUTPUT_WITH_MODE( "Output", 1, 13 )
	{ .name = "Gain", .min = 0, .max = 100, .def = 50, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = NULL },
	{ .name = "Mute", .min = 0, .max = 1, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = enumStringsOffOn },
};

static const uint8_t page1[] = { kParamGain, kParamMute };
static const uint8_t page2[] = { kParamInput, kParamOutput, kParamOutputMode };

static const _NT_parameterPage pages[] = {
	{ .name = "Gain", .numParams = ARRAY_SIZE(page1), .params = page1 },
	{ .name = "Routing", .numParams = ARRAY_SIZE(page2), .params = page2 },
};

static const _NT_parameterPages parameterPages = {
	.numPages = ARRAY_SIZE(pages),
	.pages = pages,
};

struct _gainMuteAlgorithm : public _NT_algorithm
{
	_gainMuteAlgorithm() {}
	~_gainMuteAlgorithm() {}

	float	gain;		// the gain to apply, taking the mute into account
};

_NT_DRAM_SECTION
static void	calculateRequirements( _NT_algorithmRequirements& req, const int32_t* specifications )
{
	req.numParameters = ARRAY_SIZE(parameters);
	req.sram = sizeof(_gainMuteAlgorithm);
	req.dram = 0;
	req.dtc = 0;
	req.itc = 0;
}

_NT_DRAM_SECTION
static _NT_algorithm*	construct( const _NT_algorithmMemoryPtrs& ptrs, const _NT_algorithmRequirements& req, const int32_t* specifications )
{
	_gainMuteAlgorithm* alg = new (ptrs.sram) _gainMuteAlgorithm();
	alg->parameters = parameters;
	alg->parameterPages = &parameterPages;
	return alg;
}

static void	parameterChanged( _NT_algorithm* self, int p )
{
	_gainMuteAlgorithm* pThis = (_gainMuteAlgorithm*)self;
	if ( ( p == kParamGain ) || ( p == kParamMute ) )
	{
		pThis->gain = pThis->v[ kParamMute ] ? 0.0f : ( pThis->v[ kParamGain ] / 100.0f );
	}
}

static void	step( _NT_algorithm* self, float* busFrames, int numFramesBy4 )
{
	_gainMuteAlgorithm* pThis = (_gainMuteAlgorithm*)self;
	int numFrames = numFramesBy4 * 4;
	const float* in = busFrames + ( pThis->v[ kParamInput ] - 1 ) * numFrames;
	float* out = busFrames + ( pThis->v[ kParamOutput ] - 1 ) * numFrames;
	bool replace = pThis->v[ kParamOutputMode ];
	float gain = pThis->gain;
	if ( !replace )
	{
		for ( int i=0; i<numFrames; ++i )
			out[i] += in[i] * gain;
	}
	else
	{
		for ( int i=0; i<numFrames; ++i )
			out[i] = in[i] * gain;
	}
}

/*
 * Write the parameters as a flat array, exactly as the host would.
 *
 * The host has already opened the outer array, so we just write the values.
 * slot.numParameters() is the total number of parameters in the slot, which
 * includes the system parameters as well as our own, so this loop writes
 * every parameter, starting with Bypass.
 */
_NT_DRAM_SECTION
static void	serialiseParameters( _NT_algorithm* self, _NT_jsonStream& stream )
{
	_NT_slot slot;
	if ( !getOwnSlot( self, slot ) )
		return;

	uint32_t numParameters = slot.numParameters();
	for ( uint32_t p=0; p<numParameters; ++p )
	{
		slot.serialiseParameter( stream, p );
	}
}

/*
 * Read the parameters back from a flat array.
 *
 * The parser is positioned at the outer array, so first enter it with
 * beginArray(). Then loop with more(), which returns true while there is
 * another value to read, and false (moving past the closing bracket) at the
 * end.
 *
 * Every pass through the loop must consume exactly one value. If the preset
 * has more values than we have parameters (perhaps it was saved by a later
 * version of the plug-in), skip the extra ones with skipValue() rather than
 * failing.
 *
 * Return false only if the JSON is not what we expect. The host then reports
 * that the preset's parameters could not be loaded.
 */
_NT_DRAM_SECTION
static bool	deserialiseParameters( _NT_algorithm* self, _NT_jsonParse& parse )
{
	_NT_slot slot;
	if ( !getOwnSlot( self, slot ) )
		return false;

	if ( !parse.beginArray() )
		return false;

	uint32_t numParameters = slot.numParameters();
	for ( uint32_t p=0; parse.more(); ++p )
	{
		if ( p < numParameters )
		{
			if ( !slot.deserialiseParameter( parse, p ) )
				return false;
		}
		else
		{
			if ( !parse.skipValue() )
				return false;
		}
	}

	return true;
}

static const _NT_factory factory =
{
	.guid = NT_MULTICHAR( 'E', 'x', 's', '1' ),
	.name = "Gain + mute (serialisation)",
	.description = "Gain with custom parameter serialisation",
	.numSpecifications = 0,
	.specifications = NULL,
	.calculateRequirements = calculateRequirements,
	.construct = construct,
	.parameterChanged = parameterChanged,
	.step = step,
	.serialiseParameters = serialiseParameters,
	.deserialiseParameters = deserialiseParameters,
};

}	// namespace single

/*
 * Plug-in 2: a multi-channel gain with mute.
 *
 * The number of channels is a specification. Each channel has its own gain
 * and mute, and there is also a common "Mute all" parameter. As in the
 * gainMultichannel example, the channels use consecutive busses, starting
 * from the Input and Output busses.
 *
 * The parameters are saved as an array of arrays: the common parameters
 * first, then one array per channel. This is the same layout that the
 * firmware's built-in multi-channel algorithms use.
 */
namespace multi
{

enum { kMaxChannels = 8 };

// The parameters that the whole algorithm has once.
enum
{
	kParamInput,
	kParamOutput,
	kParamOutputMode,
	kParamMuteAll,

	kNumCommonParameters,
};

// The parameters that each channel has.
enum
{
	kParamGain,
	kParamMute,

	kNumPerChannelParameters,
};

// The plug-in's own index for parameter p of a channel.
// (Add NT_parameterOffset() to get the index used by the _NT_slot methods.)
static inline uint32_t	channelParameter( uint32_t channel, uint32_t p )
{
	return kNumCommonParameters + channel * kNumPerChannelParameters + p;
}

static const _NT_parameter	commonParameters[] = {
	NT_PARAMETER_AUDIO_INPUT( "Input", 1, 1 )
	NT_PARAMETER_AUDIO_OUTPUT_WITH_MODE( "Output", 1, 13 )
	{ .name = "Mute all", .min = 0, .max = 1, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = enumStringsOffOn },
};

static const _NT_parameter	perChannelParameters[] = {
	{ .name = "Gain", .min = 0, .max = 100, .def = 50, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = NULL },
	{ .name = "Mute", .min = 0, .max = 1, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = enumStringsOffOn },
};

static const uint8_t globalParams[] = { kParamMuteAll };
static const uint8_t routingParams[] = { kParamInput, kParamOutput, kParamOutputMode };

static char const * const pageNames[] = {
	"Channel 1",
	"Channel 2",
	"Channel 3",
	"Channel 4",
	"Channel 5",
	"Channel 6",
	"Channel 7",
	"Channel 8",
};

struct _gainMuteMultiAlgorithm : public _NT_algorithm
{
	_gainMuteMultiAlgorithm( uint32_t numChannels_ )
	: numChannels( numChannels_ )
	{
		// build the parameter definitions: the common ones, then a copy of the per-channel ones for each channel
		memcpy( parameterDefs, commonParameters, kNumCommonParameters * sizeof(_NT_parameter) );
		for ( uint32_t ch=0; ch<numChannels; ++ch )
		{
			memcpy( parameterDefs + channelParameter( ch, 0 ), perChannelParameters, kNumPerChannelParameters * sizeof(_NT_parameter) );

			// one page per channel
			pageDefs[ch].name = pageNames[ch];
			pageDefs[ch].numParams = kNumPerChannelParameters;
			uint8_t* p = pageParams + ch * kNumPerChannelParameters;
			pageDefs[ch].params = p;
			for ( int j=0; j<kNumPerChannelParameters; ++j )
				p[j] = channelParameter( ch, j );
		}

		// then a page for the common parameters, and one for the routing
		pageDefs[numChannels].name = "Global";
		pageDefs[numChannels].numParams = ARRAY_SIZE(globalParams);
		pageDefs[numChannels].params = globalParams;

		pageDefs[numChannels + 1].name = "Routing";
		pageDefs[numChannels + 1].numParams = ARRAY_SIZE(routingParams);
		pageDefs[numChannels + 1].params = routingParams;

		pagesDefs.numPages = numChannels + 2;
		pagesDefs.pages = pageDefs;

		// populate the _NT_algorithm members
		parameters = parameterDefs;
		parameterPages = &pagesDefs;
	}
	~_gainMuteMultiAlgorithm() {}

	void	updateGain( uint32_t ch )
	{
		bool muted = v[ kParamMuteAll ] || v[ channelParameter( ch, kParamMute ) ];
		gains[ch] = muted ? 0.0f : ( v[ channelParameter( ch, kParamGain ) ] / 100.0f );
	}

	uint32_t			numChannels;

	_NT_parameter		parameterDefs[ kNumCommonParameters + kMaxChannels * kNumPerChannelParameters ];

	_NT_parameterPages	pagesDefs;
	_NT_parameterPage	pageDefs[ kMaxChannels + 2 ];
	uint8_t				pageParams[ kMaxChannels * kNumPerChannelParameters ];

	float				gains[ kMaxChannels ];		// the gain to apply to each channel, taking the mutes into account
};

_NT_DRAM_SECTION
static void	calculateRequirements( _NT_algorithmRequirements& req, const int32_t* specifications )
{
	int32_t numChannels = specifications[0];

	req.numParameters = kNumCommonParameters + numChannels * kNumPerChannelParameters;
	req.sram = sizeof(_gainMuteMultiAlgorithm);
	req.dram = 0;
	req.dtc = 0;
	req.itc = 0;
}

_NT_DRAM_SECTION
static _NT_algorithm*	construct( const _NT_algorithmMemoryPtrs& ptrs, const _NT_algorithmRequirements& req, const int32_t* specifications )
{
	int32_t numChannels = specifications[0];

	_gainMuteMultiAlgorithm* alg = new (ptrs.sram) _gainMuteMultiAlgorithm( numChannels );
	return alg;
}

static void	parameterChanged( _NT_algorithm* self, int p )
{
	_gainMuteMultiAlgorithm* pThis = (_gainMuteMultiAlgorithm*)self;
	if ( p == kParamMuteAll )
	{
		// affects every channel
		for ( uint32_t ch=0; ch<pThis->numChannels; ++ch )
			pThis->updateGain( ch );
	}
	else if ( p >= kNumCommonParameters )
	{
		pThis->updateGain( ( p - kNumCommonParameters ) / kNumPerChannelParameters );
	}
}

// Show the channel number in front of each per-channel parameter's name, e.g. "2:Gain".
_NT_DRAM_SECTION
static int	parameterUiPrefix( _NT_algorithm* self, int p, char* buff )
{
	int len = 0;
	if ( p >= kNumCommonParameters )
	{
		int ch = ( p - kNumCommonParameters ) / kNumPerChannelParameters;
		len = NT_intToString( buff, 1 + ch );
		buff[len++] = ':';
		buff[len] = 0;
	}
	return len;
}

static void	step( _NT_algorithm* self, float* busFrames, int numFramesBy4 )
{
	_gainMuteMultiAlgorithm* pThis = (_gainMuteMultiAlgorithm*)self;
	int numFrames = numFramesBy4 * 4;
	const float* in = busFrames + ( pThis->v[ kParamInput ] - 1 ) * numFrames;
	float* out = busFrames + ( pThis->v[ kParamOutput ] - 1 ) * numFrames;
	bool replace = pThis->v[ kParamOutputMode ];
	for ( uint32_t ch=0; ch<pThis->numChannels; ++ch )
	{
		float gain = pThis->gains[ch];
		if ( !replace )
		{
			for ( int i=0; i<numFrames; ++i )
				out[i] += in[i] * gain;
		}
		else
		{
			for ( int i=0; i<numFrames; ++i )
				out[i] = in[i] * gain;
		}
		in += numFrames;
		out += numFrames;
	}
}

/*
 * Write the parameters as an array of arrays:
 *
 *		[ common parameters ], [ channel 1 ], [ channel 2 ], ...
 *
 * The host has already opened the outer array, so we open and close only the
 * inner ones.
 *
 * The common array holds the system parameters (such as Bypass) as well as
 * our own common parameters. They come first in the slot's numbering, so the
 * common array is simply slot parameters 0 to offset + kNumCommonParameters - 1.
 */
_NT_DRAM_SECTION
static void	serialiseParameters( _NT_algorithm* self, _NT_jsonStream& stream )
{
	_gainMuteMultiAlgorithm* pThis = (_gainMuteMultiAlgorithm*)self;

	_NT_slot slot;
	if ( !getOwnSlot( self, slot ) )
		return;

	uint32_t offset = NT_parameterOffset();

	// the common parameters, including the system ones
	stream.openArray();
	for ( uint32_t p=0; p<offset + kNumCommonParameters; ++p )
	{
		slot.serialiseParameter( stream, p );
	}
	stream.closeArray();

	// one array per channel
	for ( uint32_t ch=0; ch<pThis->numChannels; ++ch )
	{
		stream.openArray();
		for ( uint32_t j=0; j<kNumPerChannelParameters; ++j )
		{
			slot.serialiseParameter( stream, offset + channelParameter( ch, j ) );
		}
		stream.closeArray();
	}
}

/*
 * Read the parameters from the default flat array.
 *
 * This plug-in never writes this format. It's here to show how you would load
 * presets saved by an earlier version of a plug-in, from before it used the
 * deserialiseParameters() callback. It assumes that the earlier version had
 * the same parameters, in the same order. If it didn't, you would map each
 * old position to the matching new parameter here.
 *
 * The caller has already entered the outer array and checked that it holds
 * at least one value, which hasn't been read yet. Calling more() again before
 * reading that value is fine; it just returns true again.
 */
_NT_DRAM_SECTION
static bool	deserialiseFlatParameters( _NT_slot& slot, _NT_jsonParse& parse )
{
	uint32_t numParameters = slot.numParameters();
	for ( uint32_t p=0; parse.more(); ++p )
	{
		if ( p < numParameters )
		{
			if ( !slot.deserialiseParameter( parse, p ) )
				return false;
		}
		else
		{
			if ( !parse.skipValue() )
				return false;
		}
	}
	return true;
}

/*
 * Read the parameters back from the array of arrays.
 *
 * This is written to be tolerant of presets that don't exactly match the
 * current algorithm:
 *
 *	- An array that is shorter than expected (for example, from a version of
 *	  the plug-in that had fewer parameters) leaves the missing parameters
 *	  at their default values.
 *	- Extra values in an array (from a later version with more parameters)
 *	  are skipped.
 *	- Extra channels (from a preset saved with more channels than the current
 *	  specification) are skipped.
 *	- A preset in the default flat format is passed to
 *	  deserialiseFlatParameters().
 *
 * Every loop pass consumes exactly one value, and every array that we enter
 * with beginArray() is left by the final call to more() that returns false.
 */
_NT_DRAM_SECTION
static bool	deserialiseParameters( _NT_algorithm* self, _NT_jsonParse& parse )
{
	_gainMuteMultiAlgorithm* pThis = (_gainMuteMultiAlgorithm*)self;

	_NT_slot slot;
	if ( !getOwnSlot( self, slot ) )
		return false;

	uint32_t offset = NT_parameterOffset();

	// enter the outer array
	if ( !parse.beginArray() )
		return false;

	// an empty array is valid, if unusual: there's nothing to load
	if ( !parse.more() )
		return true;

	// In our format, the first value is the array of common parameters.
	// beginArray() returns false, without moving, if the value is not an array,
	// so we can use it to tell our format from the default flat one.
	if ( !parse.beginArray() )
		return deserialiseFlatParameters( slot, parse );

	// the common parameters, including the system ones
	for ( uint32_t p=0; parse.more(); ++p )
	{
		if ( p < offset + kNumCommonParameters )
		{
			if ( !slot.deserialiseParameter( parse, p ) )
				return false;
		}
		else
		{
			if ( !parse.skipValue() )
				return false;
		}
	}

	// then the channels
	for ( uint32_t ch=0; parse.more(); ++ch )
	{
		if ( ch >= pThis->numChannels )
		{
			// more channels in the preset than in this algorithm
			if ( !parse.skipValue() )
				return false;
			continue;
		}

		if ( !parse.beginArray() )
			return false;
		for ( uint32_t j=0; parse.more(); ++j )
		{
			if ( j < kNumPerChannelParameters )
			{
				if ( !slot.deserialiseParameter( parse, offset + channelParameter( ch, j ) ) )
					return false;
			}
			else
			{
				if ( !parse.skipValue() )
					return false;
			}
		}
	}

	return true;
}

static const _NT_specification specifications[] = {
	{ .name = "Channels", .min = 1, .max = kMaxChannels, .def = 2, .type = kNT_typeGeneric },
};

static const _NT_factory factory =
{
	.guid = NT_MULTICHAR( 'E', 'x', 's', '2' ),
	.name = "Gain + mute multi (serialisation)",
	.description = "Multi-channel gain with custom parameter serialisation",
	.numSpecifications = ARRAY_SIZE(specifications),
	.specifications = specifications,
	.calculateRequirements = calculateRequirements,
	.construct = construct,
	.parameterChanged = parameterChanged,
	.step = step,
	.parameterUiPrefix = parameterUiPrefix,
	.serialiseParameters = serialiseParameters,
	.deserialiseParameters = deserialiseParameters,
};

}	// namespace multi

_NT_DRAM_SECTION
uintptr_t pluginEntry( _NT_selector selector, uint32_t data )
{
	switch ( selector )
	{
	case kNT_selector_version:
		return kNT_apiVersionCurrent;
	case kNT_selector_numFactories:
		return 2;
	case kNT_selector_factoryInfo:
		switch ( data )
		{
		case 0:
			return (uintptr_t)&single::factory;
		case 1:
			return (uintptr_t)&multi::factory;
		}
		return 0;
	}
	return 0;
}

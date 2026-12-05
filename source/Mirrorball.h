#pragma once

#include "Ball.h"
#include "Controls.h"
#include "Motor.h"
#include "PassBuffer.h"
#include "Shaders.h"

#include <FFGLSDK.h>

#include "StoatworksAboutParams.h"

#include <vector>

namespace mirrorball
{

/// The exposure's reference: a spot of E_ref lux on a white wall reads as
/// white at Exposure 0 (a choice: a default spot on the back wall reads at
/// about 0.8 of white; SPEC-mirrorball.md).
constexpr double kReferenceLux = 3.0;

/// What one frame drew with: the harness reads it to build its closed forms.
struct FrameData
{
	ball::Layout layout;
	lamp::Lamp lamp;
	room::Room room;
	room::View view;
	double psi       = 0.0;///< turns, [0, 1)
	double gain      = 1.0;///< 2^Exposure / E_ref
	double roomLight = 0.0;
	int width = 0, height = 0;
	int kMax  = shaders::kMaxWindow;
	uint32_t missingBelow = 0;
	int seed  = 0;
	int frame = 0;
};

/// A test rig: the view, the lamp and the phase put exactly where a check
/// wants them. Never set by a host.
struct TestRig
{
	bool plane = false;///< an orthographic plane instead of the view
	Vec3 centre {}, normal { 0.0, 0.0, 1.0 }, upHint { 0.0, 1.0, 0.0 };
	double halfHeight = 1.0;
	bool lamp         = false;///< the lamp exactly here, aimed at the ball
	Vec3 lampPos {};
	bool psi        = false;///< the motor bypassed
	double psiTurns = 0.0;
	int soloRing = -1, soloIndex = -1;///< one facet; ring -2 is none (the spill alone)
	int kMax     = shaders::kMaxWindow;
};

/**
    The governor: when the gather is too slow for the frame (a small GPU, a
    software renderer, 4K at the widest window), it runs on a buffer `factor`
    times coarser each way, read back bilinearly. In the Over the buffer holds
    the irradiance alone and the clip, the exposure and the composite stay at
    the frame's raster; the source has no clip, so its whole picture is drawn
    coarse (on Apple's software renderer even the full-raster exposure pass
    cost 3.7 times a pass-through at 4K). The factor follows the gather's own GPU time, read back
    from timer queries a frame or more later and never waited for, so no frame
    can block on one; only timings taken at the current factor count. A finer
    factor is predicted from the cost a pixel measured at the coarser one,
    which is never cheaper (a coarse pixel's window is wider): the prediction
    errs coarse, and that is the hysteresis -- a factor it moves to never asks
    to move back. On a renderer that names itself software the first frame
    starts at the coarsest factor: there, one 720p frame at full size took 7 s.
*/
namespace governor
{
/// The gather's GPU time a frame it aims under, ms.
constexpr double kBudgetMs = 10.0;
constexpr int kMaxFactor = 32;
/// Never coarser than this many rows (4K at 32): below it a spot is a blur,
/// and the pass's fixed cost is all a timing measures.
constexpr int kMinCoarseRows = 67;
/// The coarsest factor at this raster.
int MaxFactor( int height );

/// The factor the gather's measured cost asks for at this raster, from the
/// current one (pure: the harness checks it offline).
int Factor( int current, double msPerPixel, int width, int height );
/// The first frame's factor before anything is measured: on a software
/// renderer the coarsest, the GPU's 1.
int StartFactor( bool software, int width, int height );
/// Whether GL_RENDERER names a software rasteriser.
bool IsSoftwareRenderer( const char* renderer );
} // namespace governor

/// Plugin-level negative controls.
enum PluginHook : int
{
	kPluginResetOnResize = 1 << 0///< the motor reset when the frame changes size
};

/**
    The plugin: the source (`SW Mirrorball`) and, with `isEffect`, the Over
    (`SW Mirror Over`, the spots on the clip, or the clip as the gobo). One
    class, two registrations; see SourcePlugin.cpp and EffectPlugin.cpp.

    Host indices are NOT ParamIds: each plugin declares its own dense list,
    `HostOrder( isEffect )`. The host-facing calls translate.
*/
class MirrorballPlugin : public CFFGLPlugin
{
public:
	explicit MirrorballPlugin( bool isEffect );

	FFResult InitGL( const FFGLViewportStruct* viewport ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* input ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int index, float value ) override;
	float GetFloatParameter( unsigned int index ) override;
	char* GetTextParameter( unsigned int index ) override;
	FFResult SetTextParameter( unsigned int index, const char* value ) override;
	FFResult SetTime( double time ) override;
	void SetBeatInfo( float bpm, float barPhase ) override;

	bool IsEffect() const
	{
		return isEffect;
	}
	int HostIndexOf( unsigned int id ) const
	{
		return id < PT_COUNT ? idToHost[ id ] : -1;
	}
	void SetById( unsigned int id, float value );
	float GetById( unsigned int id ) const
	{
		return id < PT_COUNT ? params[ id ] : 0.0f;
	}

	//The harness's hooks. A host never calls these.
	void SetClockScaleForTest( double scale )
	{
		clockScale = scale;
	}
	void SetHooksForTest( int bits )
	{
		hooks = bits;
	}
	void SetMotorHooksForTest( int bits )
	{
		motor.SetHooksForTest( bits );
	}
	void SetPluginHooksForTest( int bits )
	{
		pluginHooks = bits;
	}
	void SetRigForTest( const TestRig& rig )
	{
		testRig = rig;
	}
	/// 0: the governor runs; N > 0: the factor is pinned at N (the harness
	/// pins 1, so every picture check sees the full-size gather).
	void SetGovernorForTest( int pin )
	{
		governorPin = pin;
	}
	/// Pretend GL_RENDERER named a software rasteriser (the start factor).
	void SetSoftwareForTest( bool software )
	{
		softwareRenderer = software;
	}
	int GovernorFactor() const
	{
		return factor;
	}
	double GovernorCost() const
	{
		return costPerPixel;
	}
	const FrameData& LastFrame() const
	{
		return frame;
	}
	const MotorState& MotorForTest() const
	{
		return motor;
	}
	double HostNow() const
	{
		return now;
	}

private:
	void UpdateClock();
	void drawGobo( const FFGLTextureStruct* input, int kind );
	void uploadRings();
	void drawFinal( const FFGLTextureStruct* input, const GLint* hostViewport, GLuint hostFBO, int width, int height, int passStage, bool intoCoarse );
	void readTimings();
	bool beginTiming( size_t pixels );
	void endTiming();

	GLint where( const ffglex::FFGLShader& shader, const char* name );
	void uniform( const ffglex::FFGLShader& shader, const char* name, int v );
	void uniform( const ffglex::FFGLShader& shader, const char* name, float v );
	void uniform( const ffglex::FFGLShader& shader, const char* name, float a, float b );
	void uniform( const ffglex::FFGLShader& shader, const char* name, const Vec3& v );
	std::vector< std::pair< std::pair< GLuint, const char* >, GLint > > uniformCache;

	const bool isEffect;
	const std::vector< unsigned int >& hostOrder;
	int idToHost[ PT_COUNT ];
	float params[ PT_COUNT ] = {};

	ffglex::FFGLShader goboShader, finalShader;
	ffglex::FFGLScreenQuad quad;
	PassBuffer gobo;     ///< RGBA16F, mipmapped
	PassBuffer ringTable;///< RGBA32F kMaxRings x 1: sin phi, cos phi, N, offset
	PassBuffer coarse;   ///< RGBA16F, the irradiance at 1 / factor (the governor's)
	int goboBuilt = -1;
	double ringsDiameter = -1.0, ringsFacet = -1.0;

	MotorState motor;
	FrameData frame;
	TestRig testRig;
	int lastWidth = 0, lastHeight = 0;

	//The clock (double throughout: Resolume's has been seen at ~499 million ms).
	double hostTime     = -1.0;
	double now          = 0.0;
	double lastNow      = -1.0;
	double clockScale   = 0.0;
	double wallStart    = -1.0;
	double lastRawTime  = -1.0;
	double lastWallTime = -1.0;
	int secondsVotes = 0, millisVotes = 0, clockFrames = 0;
	bool settledJump = false;

	float bpm          = 120.0f;
	float barPhase     = 0.0f;
	float lastBarPhase = -1.0f;
	bool hostBeatSeen  = false;

	int hooks       = 0;
	int pluginHooks = 0;

	//The governor.
	static constexpr int kQueries = 4;
	int factor            = 1;
	int governorPin       = 0;
	bool softwareRenderer = false;
	bool timerQueries     = false;
	bool factorChosen     = false;
	double costPerPixel   = -1.0;///< ms a pixel of the gather, smoothed
	GLuint queries[ kQueries ] {};
	size_t queryPixels[ kQueries ] {};
	int queryFactor[ kQueries ] {};
	bool queryBusy[ kQueries ] {};
	int queryNext    = 0;
	int queryRunning = -1;

	//The fleet's repeat guard: Resolume draws each instant more than once.
	double lastGuardTime = -1.0;
	int repeatRun        = 0;
};

} // namespace mirrorball

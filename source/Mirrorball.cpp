#include "Mirrorball.h"

#include "ArenaPresets.h"

#include "Diag.h"
#include "GLState.h"

//FFGLSDK.h includes every other scoped binding and omits this one (SDK
//b1afaf9), so it has to be asked for by name.
#include <ffglex/FFGLScopedFBOBinding.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <string>

using namespace ffglex;

namespace mirrorball
{
namespace
{
/// Frames that must agree before the host's clock unit is settled.
constexpr int kClockVotes = 4;
/// Host seconds a single frame may advance by: a stalled host must not
/// throw the ball a tenth of a second of motion at once.
constexpr double kMaxFrameDelta = 0.1;
/// The lamp stays this far off the ball's surface.
constexpr double kLampClearance = 0.15;
/// The fleet's repeat guard: a draw whose host time moved by less than this
/// (and not backwards) draws the same instant again and advances nothing,
/// for up to kMaxRepeats in a row; past that the clock has stopped and every
/// call counts again.
constexpr double kRepeatSeconds = 0.0005;
constexpr int kMaxRepeats       = 8;

double wallSeconds()
{
	using namespace std::chrono;
	static const steady_clock::time_point start = steady_clock::now();
	return duration_cast< duration< double > >( steady_clock::now() - start ).count();
}

std::string glStringOrUnknown( GLenum name )
{
	const GLubyte* value = glGetString( name );
	return value ? reinterpret_cast< const char* >( value ) : "unknown";
}

/// Every pass here writes every texel of its target, so what the target held
/// does not matter -- but Apple's GL runs on Metal, where binding a
/// framebuffer LOADS the attachment unless it is cleared first. A clear
/// becomes the pass's load action, which costs nothing.
void discardTarget()
{
	glClearColor( 0.0f, 0.0f, 0.0f, 0.0f );
	glClear( GL_COLOR_BUFFER_BIT );
}
} // namespace

static_assert( PT_COUNT - PT_ABOUT_TEXT == stoatworks::about::kParamCount, "the About run no longer matches StoatworksAbout.h" );

//---------------------------------------------------------------------------
int governor::MaxFactor( int height )
{
	return std::clamp( height / kMinCoarseRows, 1, kMaxFactor );
}

int governor::Factor( int current, double msPerPixel, int width, int height )
{
	const int f = std::clamp( current, 1, MaxFactor( height ) );
	if( !( msPerPixel > 0.0 ) || !std::isfinite( msPerPixel ) || width <= 0 || height <= 0 )
		return f;
	//The gather's time at factor f is msPerPixel x W H / f^2: the smallest f
	//that fits the budget. Measured at the current factor, so a finer one is
	//predicted no cheaper than it will be (see the namespace's note).
	const double need = std::sqrt( msPerPixel * static_cast< double >( width ) * static_cast< double >( height ) / kBudgetMs );
	return std::clamp( static_cast< int >( std::ceil( std::min( need, static_cast< double >( kMaxFactor ) ) ) ), 1, MaxFactor( height ) );
}

int governor::StartFactor( bool software, int width, int height )
{
	return software && width > 0 && height > 0 ? MaxFactor( height ) : 1;
}

bool governor::IsSoftwareRenderer( const char* renderer )
{
	if( renderer == nullptr )
		return false;
	std::string r( renderer );
	for( char& c : r )
		c = static_cast< char >( std::tolower( static_cast< unsigned char >( c ) ) );
	for( const char* name : { "software", "llvmpipe", "softpipe", "swiftshader", "basic render", "gdi generic", "warp" } )
		if( r.find( name ) != std::string::npos )
			return true;
	return false;
}

//---------------------------------------------------------------------------
namespace
{
// The preset installer logs once, from the first constructor in Resolume, which
// can come before InitGL has opened the log: open it here (idempotent, and
// mkdir(2) rather than a shell) rather than lose the line.
[[maybe_unused]] void presetLog( const std::string& message )
{
	mirrorball::diag::init();
	mirrorball::diag::info( message );
}
} // namespace

MirrorballPlugin::MirrorballPlugin( bool effect ) :
	isEffect( effect ),
	hostOrder( HostOrder( effect ) )
{
	SetMinInputs( isEffect ? 1 : 0 );
	SetMaxInputs( isEffect ? 1 : 0 );

	//The motor turns in revolutions a minute and steps on the beat, so the
	//plugin has to know what a second is.
	SetTimeSupported( true );

	std::fill( std::begin( idToHost ), std::end( idToHost ), -1 );
	for( size_t i = 0; i < hostOrder.size(); ++i )
		idToHost[ hostOrder[ i ] ] = static_cast< int >( i );

	for( unsigned int id = 0; id < PT_ABOUT_TEXT; ++id )
		params[ id ] = DefaultOf( id, isEffect );

	for( unsigned int host = 0; host < hostOrder.size(); ++host )
	{
		const unsigned int id = hostOrder[ host ];
		if( id >= PT_ABOUT_TEXT )
			break;
		const ControlInfo& info = InfoOf( id );
		switch( info.kind )
		{
		case Kind::Standard: SetParamInfo( host, info.name, FF_TYPE_STANDARD, params[ id ] ); break;
		case Kind::Integer:
			SetParamInfo( host, info.name, FF_TYPE_INTEGER, params[ id ] );
			SetParamRange( host, info.low, info.high );
			break;
		case Kind::Option:
			SetOptionParamInfo( host, info.name, static_cast< unsigned int >( info.optionCount ), params[ id ] );
			for( int i = 0; i < info.optionCount; ++i )
				SetParamElementInfo( host, static_cast< unsigned int >( i ), info.options[ i ], static_cast< float >( i ) );
			break;
		}
		SetParamGroup( host, info.group );
	}

	// The About block, last. Inline rather than through a helper: SetParamInfo
	// is protected on CFFGLPlugin, so nothing outside the class can call it.
	const unsigned int aboutHost = static_cast< unsigned int >( idToHost[ PT_ABOUT_TEXT ] );
	SetParamInfo( aboutHost, "About", FF_TYPE_TEXT, stoatworks::about::defaultText() );
	{
		FFUInt32 aboutId = aboutHost + 1;
		for( const auto& b : stoatworks::about::buttons() )
			SetParamInfo( aboutId++, b.label, FF_TYPE_EVENT, false );
	}
	for( FFUInt32 i = aboutHost; i < hostOrder.size(); ++i )
		SetParamGroup( i, "About" );

	// Resolume's own preset menu: write the bundled presets into its preset
	// folder before Arena reads it. Once per process; nothing outside Resolume.
#if !defined( __EMSCRIPTEN__ )
	stoatworks::arena_presets::installBundled( &presetLog );
#endif
}

//---------------------------------------------------------------------------
GLint MirrorballPlugin::where( const FFGLShader& shader, const char* name )
{
	//Keyed by the literal's address: every name here is a string literal.
	const auto key = std::make_pair( shader.GetGLID(), name );
	for( const auto& entry : uniformCache )
		if( entry.first == key )
			return entry.second;
	const GLint location = glGetUniformLocation( shader.GetGLID(), name );
	uniformCache.emplace_back( key, location );
	return location;
}
void MirrorballPlugin::uniform( const FFGLShader& shader, const char* name, int v )
{
	glUniform1i( where( shader, name ), v );
}
void MirrorballPlugin::uniform( const FFGLShader& shader, const char* name, float v )
{
	glUniform1f( where( shader, name ), v );
}
void MirrorballPlugin::uniform( const FFGLShader& shader, const char* name, float a, float b )
{
	glUniform2f( where( shader, name ), a, b );
}
void MirrorballPlugin::uniform( const FFGLShader& shader, const char* name, const Vec3& v )
{
	glUniform3f( where( shader, name ), static_cast< float >( v[ 0 ] ), static_cast< float >( v[ 1 ] ), static_cast< float >( v[ 2 ] ) );
}

//---------------------------------------------------------------------------
FFResult MirrorballPlugin::InitGL( const FFGLViewportStruct* vp )
{
	//Compiling and building the quad through ffglex leave the vertex array,
	//the array buffer and the program at 0: the host's, put back.
	ScopedGLState restore;
	diag::init();
	const std::string renderer = glStringOrUnknown( GL_RENDERER );
	diag::info( std::string( "GL vendor=" ) + glStringOrUnknown( GL_VENDOR ) + " renderer=" + renderer
	            + " version=" + glStringOrUnknown( GL_VERSION ) + ( isEffect ? " (Over)" : " (source)" ) );
	softwareRenderer = softwareRenderer || governor::IsSoftwareRenderer( renderer.c_str() );
	if( softwareRenderer )
		diag::info( "a software renderer: the spots start coarse and the governor sizes them to the frame time" );

	const std::string vertex = std::string( shaders::kVersion ) + shaders::kQuadVertex;
	struct Stage
	{
		FFGLShader* shader;
		shaders::Pass pass;
		const char* name;
	};
	const Stage stages[] = {
		{ &goboShader, shaders::Pass::Gobo, "gobo" },
		{ &finalShader, shaders::Pass::Final, "final" },
	};
	for( const Stage& stage : stages )
	{
		const std::string fragment = shaders::Assemble( stage.pass );
		if( stage.shader->Compile( vertex.c_str(), fragment.c_str() ) )
			continue;
		//Returning FF_FAIL is invisible to the operator: the plugin simply
		//does nothing in Resolume. These lines are the only record of which
		//pass it was.
		diag::error( std::string( "the " ) + stage.name + " shader failed to compile - the plugin will do nothing" );
		FFGLLog::LogToHost( "Mirrorball: shader failed to compile" );
		DeInitGL();
		return FF_FAIL;
	}
	if( !quad.Initialise() )
	{
		diag::error( "quad geometry failed to initialise" );
		DeInitGL();
		return FF_FAIL;
	}
#if !defined( __EMSCRIPTEN__ )
	//WebGL2 has no GL_TIME_ELAPSED: the page's governor stays at 1.
	glGenQueries( kQueries, queries );
	timerQueries = queries[ 0 ] != 0;
#endif
	diag::info( "initialised" );
	return CFFGLPlugin::InitGL( vp );
}

//---------------------------------------------------------------------------
void MirrorballPlugin::drawGobo( const FFGLTextureStruct* input, int kind )
{
	{
		ScopedFBOBinding target( gobo.GetGLID(), ScopedFBOBinding::RB_REVERT );
		glViewport( 0, 0, shaders::kGoboSize, shaders::kGoboSize );
		discardTarget();
		glUseProgram( goboShader.GetGLID() );
		//Always a real texture on the clip's unit, even in the source: a
		//sampler on texture 0 is "unloadable" to Apple's GL (boreal's trap).
		bindUnit( 0, input != nullptr ? input->Handle : ringTable.TextureID() );
		uniform( goboShader, "InputTexture", 0 );
		if( input != nullptr )
		{
			const FFGLTexCoords maxCoords = GetMaxGLTexCoords( *input );
			uniform( goboShader, "MaxUV", maxCoords.s, maxCoords.t );
			uniform( goboShader, "ClipAspect", static_cast< float >( input->Width ) / static_cast< float >( std::max( input->Height, 1u ) ) );
		}
		else
		{
			uniform( goboShader, "MaxUV", 1.0f, 1.0f );
			uniform( goboShader, "ClipAspect", 1.0f );
		}
		uniform( goboShader, "GoboKind", kind );
		uniform( goboShader, "Hooks", hooks );
		quad.Draw();
		unbindTextureUnits( 1 );
		glUseProgram( 0 );
	}
	gobo.GenerateMipmaps();
	goboBuilt = kind;
}

void MirrorballPlugin::uploadRings()
{
	std::vector< float > texels( static_cast< size_t >( ball::kMaxRings ) * 4, 0.0f );
	for( int k = 0; k < frame.layout.Rings(); ++k )
	{
		const ball::Ring& r                     = frame.layout.rings[ static_cast< size_t >( k ) ];
		texels[ static_cast< size_t >( k ) * 4 + 0 ] = static_cast< float >( r.sinPhi );
		texels[ static_cast< size_t >( k ) * 4 + 1 ] = static_cast< float >( r.cosPhi );
		texels[ static_cast< size_t >( k ) * 4 + 2 ] = static_cast< float >( r.count );
		texels[ static_cast< size_t >( k ) * 4 + 3 ] = static_cast< float >( r.offset );
	}
	bindUnit( 0, ringTable.TextureID() );
	glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 0, ball::kMaxRings, 1, GL_RGBA, GL_FLOAT, texels.data() );
	glBindTexture( GL_TEXTURE_2D, 0 );
}

void MirrorballPlugin::drawFinal( const FFGLTextureStruct* input, const GLint* hostViewport, GLuint hostFBO, int width, int height, int passStage,
                                  bool intoCoarse )
{
	const int coarseWidth = static_cast< int >( coarse.GetWidth() ), coarseHeight = static_cast< int >( coarse.GetHeight() );
	if( intoCoarse )
	{
		glBindFramebuffer( GL_FRAMEBUFFER, coarse.GetGLID() );
		glViewport( 0, 0, coarseWidth, coarseHeight );
		discardTarget();
	}
	else
	{
		glBindFramebuffer( GL_FRAMEBUFFER, hostFBO );
		glViewport( hostViewport[ 0 ], hostViewport[ 1 ], hostViewport[ 2 ], hostViewport[ 3 ] );
	}
	glUseProgram( finalShader.GetGLID() );
	bindUnit( 0, ringTable.TextureID() );
	bindUnit( 1, gobo.TextureID() );
	bindUnit( 2, input != nullptr ? input->Handle : ringTable.TextureID() );
	//Always a real texture on every sampler's unit (Apple's "unloadable" trap).
	bindUnit( 3, passStage >= 2 ? coarse.TextureID() : ringTable.TextureID() );
	uniform( finalShader, "RingTable", 0 );
	uniform( finalShader, "Gobo", 1 );
	uniform( finalShader, "InputTexture", 2 );
	uniform( finalShader, "CoarseE", 3 );
	uniform( finalShader, "Stage", passStage );

	const room::View& v = frame.view;
	const double aspect = static_cast< double >( width ) / std::max( height, 1 );
	uniform( finalShader, "ViewMode", v.ortho ? 1 : 0 );
	uniform( finalShader, "Eye", v.eye );
	uniform( finalShader, "Forward", v.forward );
	uniform( finalShader, "Right", v.right );
	uniform( finalShader, "Up", v.up );
	uniform( finalShader, "TanHalf", static_cast< float >( v.tanHalfV * aspect ), static_cast< float >( v.tanHalfV ) );
	uniform( finalShader, "PlaneCentre", v.centre );
	uniform( finalShader, "PlaneRight", v.right );
	uniform( finalShader, "PlaneUp", v.up );
	uniform( finalShader, "PlaneNormal", v.normal );
	uniform( finalShader, "PlaneHalf", static_cast< float >( v.halfHeight * aspect ), static_cast< float >( v.halfHeight ) );
	uniform( finalShader, "BoxMin", frame.room.min );
	uniform( finalShader, "BoxMax", frame.room.max );
	uniform( finalShader, "WallAlbedo", static_cast< float >( room::kWallAlbedo ) );
	uniform( finalShader, "CeilingAlbedo", static_cast< float >( room::kCeilingAlbedo ) );
	uniform( finalShader, "FloorAlbedo", static_cast< float >( room::kFloorAlbedo ) );

	const ball::Layout& b = frame.layout;
	uniform( finalShader, "BallRadius", static_cast< float >( b.radius ) );
	uniform( finalShader, "FacetSize", static_cast< float >( b.facet ) );
	uniform( finalShader, "Delta", static_cast< float >( b.delta ) );
	uniform( finalShader, "Rings", b.Rings() );
	uniform( finalShader, "Psi", static_cast< float >( frame.psi ) );
	glUniform1ui( where( finalShader, "MissingBelow" ), frame.missingBelow );
	uniform( finalShader, "Seed", frame.seed );
	uniform( finalShader, "FrameSalt", frame.frame );
	glUniform2i( where( finalShader, "Solo" ), testRig.soloRing, testRig.soloIndex );
	uniform( finalShader, "KMax", frame.kMax );

	const lamp::Lamp& l = frame.lamp;
	double rgb[ 3 ];
	ColourOf( static_cast< Colour >( OptionIndex( params[ PT_COLOUR ], static_cast< int >( Colour::Count ) ) ), rgb );
	uniform( finalShader, "LampPos", l.position );
	uniform( finalShader, "LampAxis", l.axis );
	uniform( finalShader, "LampRight", l.right );
	uniform( finalShader, "LampUp", l.up );
	uniform( finalShader, "TanAlpha", static_cast< float >( l.tanAlpha ) );
	uniform( finalShader, "Alpha", static_cast< float >( l.alpha ) );
	uniform( finalShader, "PupilRadius", static_cast< float >( 0.5 * lamp::kPupilDiameter ) );
	uniform( finalShader, "Luminance", Vec3 { ball::kReflectance * l.luminance * rgb[ 0 ], ball::kReflectance * l.luminance * rgb[ 1 ],
	                                          ball::kReflectance * l.luminance * rgb[ 2 ] } );
	uniform( finalShader, "Intensity", Vec3 { l.intensity * rgb[ 0 ], l.intensity * rgb[ 1 ], l.intensity * rgb[ 2 ] } );
	uniform( finalShader, "Reflectance", static_cast< float >( ball::kReflectance ) );

	uniform( finalShader, "Gain", static_cast< float >( frame.gain ) );
	uniform( finalShader, "RoomLight", static_cast< float >( frame.roomLight ) );
	uniform( finalShader, "IsOver", isEffect ? 1 : 0 );
	uniform( finalShader, "ClipAs", isEffect ? OptionIndex( params[ PT_CLIP_AS ], static_cast< int >( ClipAs::Count ) ) : 0 );
	uniform( finalShader, "MixAmount", isEffect ? std::clamp( params[ PT_MIX ], 0.0f, 1.0f ) : 1.0f );
	if( intoCoarse )
	{
		glUniform4i( where( finalShader, "Viewport" ), 0, 0, coarseWidth, coarseHeight );
		//Stage 1, the irradiance alone, as the raw hook writes it.
		const int coarseHooks = passStage == 1 ? ( hooks & ~( shaders::kHookCoverage | shaders::kHookCount | shaders::kHookGoboOut ) ) | shaders::kHookRaw : hooks;
		uniform( finalShader, "Hooks", coarseHooks );
	}
	else
	{
		glUniform4i( where( finalShader, "Viewport" ), hostViewport[ 0 ], hostViewport[ 1 ], width, height );
		uniform( finalShader, "Hooks", hooks );
	}
	quad.Draw();
	unbindTextureUnits( 4 );
	glActiveTexture( GL_TEXTURE0 );
	glUseProgram( 0 );
}

//---------------------------------------------------------------------------
// The governor's clock: GL_TIME_ELAPSED around the gather, read back only
// once the GPU says it is ready, never waited for.
//---------------------------------------------------------------------------
bool MirrorballPlugin::beginTiming( size_t pixels )
{
#if defined( __EMSCRIPTEN__ )
	(void)pixels;
	return false;
#else
	if( !timerQueries || governorPin > 0 || pixels == 0 || queryBusy[ queryNext ] )
		return false;
	//A host timing its own frame: GL_TIME_ELAPSED queries do not nest.
	GLint current = 0;
	glGetQueryiv( GL_TIME_ELAPSED, GL_CURRENT_QUERY, &current );
	if( current != 0 )
		return false;
	glBeginQuery( GL_TIME_ELAPSED, queries[ queryNext ] );
	queryPixels[ queryNext ] = pixels;
	queryFactor[ queryNext ] = factor;
	queryRunning             = queryNext;
	return true;
#endif
}

void MirrorballPlugin::endTiming()
{
#if !defined( __EMSCRIPTEN__ )
	if( queryRunning < 0 )
		return;
	glEndQuery( GL_TIME_ELAPSED );
	queryBusy[ queryRunning ] = true;
	queryNext                 = ( queryRunning + 1 ) % kQueries;
	queryRunning              = -1;
#endif
}

void MirrorballPlugin::readTimings()
{
#if !defined( __EMSCRIPTEN__ )
	for( int i = 0; i < kQueries; ++i )
	{
		const int slot = ( queryNext + i ) % kQueries;//oldest first
		if( !queryBusy[ slot ] )
			continue;
		GLint ready = 0;
		glGetQueryObjectiv( queries[ slot ], GL_QUERY_RESULT_AVAILABLE, &ready );
		if( !ready )
			continue;
		GLuint64 ns = 0;
		glGetQueryObjectui64v( queries[ slot ], GL_QUERY_RESULT, &ns );
		queryBusy[ slot ] = false;
		if( queryFactor[ slot ] != factor )
			continue;//timed at another factor: its cost a pixel is another's
		const double perPixel = static_cast< double >( ns ) * 1e-6 / static_cast< double >( queryPixels[ slot ] );
		costPerPixel          = costPerPixel > 0.0 ? 0.5 * ( costPerPixel + perPixel ) : perPixel;
	}
#endif
}

//---------------------------------------------------------------------------
void MirrorballPlugin::UpdateClock()
{
	const double wallNow = wallSeconds();
	if( wallStart < 0.0 )
		wallStart = wallNow;
	const double raw = hostTime;

	//Resolume has been seen sending both seconds and milliseconds through
	//SetTime, and nothing in the call says which. Vote on it against the wall
	//clock for a few frames, then stop asking (rosette's, by way of haze).
	if( clockScale == 0.0 && raw >= 0.0 && lastRawTime >= 0.0 && lastWallTime >= 0.0 )
	{
		const double hostDelta = raw - lastRawTime;
		const double wallDelta = wallNow - lastWallTime;
		if( hostDelta > 0.0 && wallDelta >= 0.0005 )
		{
			const double ratio = hostDelta / wallDelta;
			if( ratio > 0.1 && ratio < 10.0 )
				++secondsVotes;
			else if( ratio > 100.0 && ratio < 10000.0 )
				++millisVotes;
			if( secondsVotes >= kClockVotes || millisVotes >= kClockVotes )
			{
				clockScale  = millisVotes > secondsVotes ? 0.001 : 1.0;
				settledJump = true;//wall time to the host's own: no dt across it
			}
		}
	}
	if( raw >= 0.0 )
		lastRawTime = raw;
	lastWallTime = wallNow;

	now = ( raw >= 0.0 && clockScale != 0.0 ) ? raw * clockScale : wallNow - wallStart;
	if( ++clockFrames == 60 )
		diag::info( "host clock at frame 60: raw=" + std::to_string( raw ) + " scale=" + std::to_string( clockScale )
		            + " seconds=" + std::to_string( now ) );
}

//---------------------------------------------------------------------------
FFResult MirrorballPlugin::ProcessOpenGL( ProcessOpenGLStruct* pgl )
{
	if( pgl == nullptr )
		return FF_FAIL;
	const FFGLTextureStruct* input = nullptr;
	if( isEffect )
	{
		if( pgl->numInputTextures < 1 || pgl->inputTextures[ 0 ] == nullptr )
			return FF_FAIL;
		input = pgl->inputTextures[ 0 ];
	}

	//The host's state, put back however this returns.
	ScopedGLState restore;
	const GLint* hostViewport = restore.saved.viewport;
	glDisable( GL_BLEND );

	const int width  = input != nullptr ? static_cast< int >( input->Width ) : hostViewport[ 2 ];
	const int height = input != nullptr ? static_cast< int >( input->Height ) : hostViewport[ 3 ];
	if( width <= 0 || height <= 0 )
		return FF_FAIL;
	if( ( pluginHooks & kPluginResetOnResize ) && lastWidth > 0 && ( width != lastWidth || height != lastHeight ) )
		motor.Reset();
	lastWidth  = width;
	lastHeight = height;

	//---------------------------------------------------------------------
	// The repeat guard (the fleet's): the same instant drawn again draws the
	// same picture and advances nothing.
	//---------------------------------------------------------------------
	bool repeat = false;
	if( hostTime >= 0.0 && lastGuardTime >= 0.0 )
	{
		const double moved = ( hostTime - lastGuardTime ) * ( clockScale != 0.0 ? clockScale : 1.0 );
		if( moved >= 0.0 && moved < kRepeatSeconds && ++repeatRun <= kMaxRepeats )
			repeat = true;
		else
			repeatRun = 0;
	}
	if( !repeat )
		lastGuardTime = hostTime;

	//---------------------------------------------------------------------
	// Time and the beat; the motor.
	//---------------------------------------------------------------------
	double dt = 0.0;
	if( !repeat )
	{
		const double previous = lastNow;
		UpdateClock();
		if( settledJump )
		{
			//The clock moved from the wall's to the host's: no time passes
			//across the switch, and the glides in flight keep their place.
			settledJump = false;
			if( previous >= 0.0 )
				motor.Shift( now - previous );
		}
		else if( previous >= 0.0 )
		{
			//A frame advances by at most kMaxFrameDelta, and never backwards;
			//whatever the clock jumped beyond that moves the glides with it.
			const double step = now - previous;
			dt                = std::clamp( step, 0.0, kMaxFrameDelta );
			if( step != dt )
				motor.Shift( step - dt );
		}
		lastNow = now;
	}
	if( barPhase != lastBarPhase && lastBarPhase >= 0.0f )
		hostBeatSeen = true;
	lastBarPhase = barPhase;

	MotorInputs in;
	in.mode      = static_cast< Motor >( OptionIndex( params[ PT_MOTOR ], static_cast< int >( Motor::Count ) ) );
	in.rpm       = SpeedFromParam( params[ PT_SPEED ] );
	in.stepOn    = static_cast< StepOn >( OptionIndex( params[ PT_STEP_ON ], static_cast< int >( StepOn::Count ) ) );
	in.stepTurns = StepAngleFromParam( params[ PT_STEP_ANGLE ] ) / 360.0;
	in.glide     = GlideFromParam( params[ PT_GLIDE ] );
	in.bpm       = bpm;
	in.barPhase  = barPhase;
	in.hostBeat  = hostBeatSeen;
	if( !repeat )
		motor.Advance( now, dt, in );

	//---------------------------------------------------------------------
	// The ball, the lamp, the room, the view.
	//---------------------------------------------------------------------
	const double diameter = DiameterFromParam( params[ PT_DIAMETER ] );
	const double facet    = FacetFromParam( params[ PT_FACET_SIZE ] );
	if( diameter != ringsDiameter || facet != ringsFacet )
		frame.layout = ball::Build( diameter, facet );

	frame.room = room::Of( RoomFromParam( params[ PT_ROOM ] ) );
	if( testRig.lamp )
		frame.lamp = lamp::At( testRig.lampPos, BeamFromParam( params[ PT_BEAM ] ) );
	else
		frame.lamp = lamp::Place( std::max( ThrowFromParam( params[ PT_THROW ] ), frame.layout.radius + kLampClearance ),
		                          ElevationFromParam( params[ PT_ELEVATION ] ), BearingFromParam( params[ PT_BEARING ] ),
		                          BeamFromParam( params[ PT_BEAM ] ), frame.room );

	const View view = isEffect ? View::Wall : static_cast< View >( OptionIndex( params[ PT_VIEW ], static_cast< int >( View::Count ) ) );
	if( testRig.plane )
		frame.view = room::Plane( testRig.centre, testRig.normal, testRig.upHint, testRig.halfHeight );
	else
		frame.view = view == View::Wall ? room::WallPlane( frame.room ) : room::RoomCamera( frame.room );

	frame.psi          = testRig.psi ? testRig.psiTurns - std::floor( testRig.psiTurns ) : motor.Phase();
	frame.gain         = std::pow( 2.0, ExposureFromParam( params[ PT_EXPOSURE ] ) ) / kReferenceLux;
	frame.roomLight    = RoomLightFromParam( params[ PT_ROOM_LIGHT ] );
	frame.width        = width;
	frame.height       = height;
	frame.kMax         = std::max( 0, testRig.kMax );
	frame.missingBelow = ball::MissingThreshold( MissingFromParam( params[ PT_MISSING ] ) );
	frame.seed         = static_cast< int >( std::lround( std::clamp( params[ PT_SEED ], 0.0f, 999.0f ) ) );
	if( !repeat )
		++frame.frame;

	//---------------------------------------------------------------------
	// The governor: how coarse the gather runs this frame.
	//---------------------------------------------------------------------
	if( governorPin > 0 )
		factor = std::min( governorPin, governor::kMaxFactor );//a test may go past MaxFactor
	else
	{
		if( !repeat )
			readTimings();
		const int was = factor;
		if( !factorChosen )
		{
			factor       = governor::StartFactor( softwareRenderer, width, height );
			factorChosen = true;
		}
		else if( !repeat )
			factor = governor::Factor( factor, costPerPixel, width, height );
		if( factor != was )
			costPerPixel = -1.0;//measured afresh at the new factor
	}
	//The Over at Mix 0 hands the clip back and gathers nothing.
	const bool gathers = !( isEffect && params[ PT_MIX ] <= 0.0f && ( hooks & ( shaders::kHookRaw | shaders::kHookGoboOut ) ) == 0 );
	bool useCoarse     = factor > 1 && gathers;

	//---------------------------------------------------------------------
	// The buffers, allocated before anything is bound.
	//---------------------------------------------------------------------
	if( !gobo.Ensure( shaders::kGoboSize, shaders::kGoboSize, GL_RGBA16F, PassBuffer::Sampling::Mipmapped )
	    || !ringTable.Ensure( ball::kMaxRings, 1, GL_RGBA32F, PassBuffer::Sampling::Nearest ) )
	{
		diag::error( "could not allocate the buffers" );
		return FF_FAIL;
	}
	//The coarse irradiance: reallocated only when the factor or the raster
	//changes, freed when the governor is back at full size.
	if( useCoarse
	    && !coarse.Ensure( ( width + factor - 1 ) / factor, ( height + factor - 1 ) / factor, GL_RGBA16F, PassBuffer::Sampling::Linear ) )
	{
		diag::error( "could not allocate the coarse buffer: gathering at full size" );
		useCoarse = false;
	}
	if( factor == 1 && coarse.IsValid() )
		coarse.Destroy();
	if( diameter != ringsDiameter || facet != ringsFacet )
	{
		uploadRings();
		ringsDiameter = diameter;
		ringsFacet    = facet;
	}

	int kind = OptionIndex( params[ PT_GOBO ], static_cast< int >( Gobo::Count ) );
	if( isEffect && static_cast< ClipAs >( OptionIndex( params[ PT_CLIP_AS ], static_cast< int >( ClipAs::Count ) ) ) == ClipAs::Gobo )
		kind = static_cast< int >( Gobo::Clip );
	if( kind == static_cast< int >( Gobo::Clip ) || kind != goboBuilt )
		drawGobo( kind == static_cast< int >( Gobo::Clip ) ? input : nullptr, kind );
	if( useCoarse )
	{
		//The Over: the irradiance coarse, the composite full size. The source:
		//the whole picture coarse, read back.
		const bool timed = !repeat && beginTiming( static_cast< size_t >( coarse.GetWidth() ) * coarse.GetHeight() );
		drawFinal( input, hostViewport, pgl->HostFBO, width, height, isEffect ? 1 : 0, true );
		if( timed )
			endTiming();
		drawFinal( input, hostViewport, pgl->HostFBO, width, height, isEffect ? 2 : 3, false );
	}
	else
	{
		const bool timed = !repeat && gathers && beginTiming( static_cast< size_t >( width ) * static_cast< size_t >( height ) );
		drawFinal( input, hostViewport, pgl->HostFBO, width, height, 0, false );
		if( timed )
			endTiming();
	}
	return FF_SUCCESS;
}

//---------------------------------------------------------------------------
FFResult MirrorballPlugin::DeInitGL()
{
	ScopedGLState restore;
	uniformCache.clear();
	goboShader.FreeGLResources();
	finalShader.FreeGLResources();
	quad.Release();
	gobo.Destroy();
	ringTable.Destroy();
	coarse.Destroy();
#if !defined( __EMSCRIPTEN__ )
	if( queries[ 0 ] != 0 )
	{
		if( queryRunning >= 0 )
			glEndQuery( GL_TIME_ELAPSED );
		glDeleteQueries( kQueries, queries );
	}
#endif
	std::fill( std::begin( queries ), std::end( queries ), 0u );
	std::fill( std::begin( queryBusy ), std::end( queryBusy ), false );
	queryRunning  = -1;
	queryNext     = 0;
	timerQueries  = false;
	goboBuilt     = -1;
	ringsDiameter = -1.0;
	ringsFacet    = -1.0;
	return FF_SUCCESS;
}

//---------------------------------------------------------------------------
FFResult MirrorballPlugin::SetTime( double time )
{
	hostTime = time;
	return FF_SUCCESS;
}

void MirrorballPlugin::SetBeatInfo( float newBpm, float newBarPhase )
{
	CFFGLPlugin::SetBeatInfo( newBpm, newBarPhase );
	if( newBpm > 0.0f && std::isfinite( newBpm ) )
		bpm = newBpm;
	if( std::isfinite( newBarPhase ) )
		barPhase = newBarPhase - std::floor( newBarPhase );
}

char* MirrorballPlugin::GetTextParameter( unsigned int index )
{
	if( index < hostOrder.size() && hostOrder[ index ] == PT_ABOUT_TEXT )
	{
		static const std::string text = stoatworks::about::textParam( 0 );
		return const_cast< char* >( text.c_str() );
	}
	return CFFGLPlugin::GetTextParameter( index );
}

FFResult MirrorballPlugin::SetTextParameter( unsigned int index, const char* value )
{
	if( index < hostOrder.size() && hostOrder[ index ] == PT_ABOUT_TEXT )
		return FF_SUCCESS;
	return CFFGLPlugin::SetTextParameter( index, value );
}

void MirrorballPlugin::SetById( unsigned int id, float value )
{
	if( id >= PT_COUNT || idToHost[ id ] < 0 )
		return;
	SetFloatParameter( static_cast< unsigned int >( idToHost[ id ] ), value );
}

FFResult MirrorballPlugin::SetFloatParameter( unsigned int index, float value )
{
	if( index >= hostOrder.size() )
		return FF_FAIL;
	const unsigned int id = hostOrder[ index ];

	// The About buttons open a browser and store nothing.
	if( id >= PT_ABOUT_TEXT )
		return stoatworks::about::handleParam( id - PT_ABOUT_TEXT, value ) ? FF_SUCCESS : FF_FAIL;
	params[ id ] = value;
	return FF_SUCCESS;
}

float MirrorballPlugin::GetFloatParameter( unsigned int index )
{
	return index < hostOrder.size() ? params[ hostOrder[ index ] ] : 0.0f;
}

} // namespace mirrorball

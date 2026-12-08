#define NCINE_INCLUDE_OPENGL
#include "common_headers.h"
#include "common_macros.h"
#include "IGfxDevice.h"
#include "GLDepthTest.h"
#include "GLBlending.h"
#include "GLViewport.h"

#if defined(WITH_SCENEGRAPH) || defined(__EMSCRIPTEN__)
	#include "Application.h"
#endif

#if defined(WITH_QT5) || defined(WITH_QT6)
	#include "GLClearColor.h"
#endif

#ifdef __EMSCRIPTEN__
	#include <emscripten.h>
	#include <emscripten/html5.h>
	#include "IAppEventHandler.h"
#endif

namespace ncine {

#ifdef __EMSCRIPTEN__
EM_BOOL IGfxDevice::resize_callback(int eventType, const EmscriptenUiEvent *event, void *userData)
{
	IGfxDevice *gfxDevice = reinterpret_cast<IGfxDevice *>(userData);

	// A fixed size canvas follows the browser size only in fullscreen
	if (gfxDevice->isResizable_ == false)
	{
		EmscriptenFullscreenChangeEvent fsce;
		emscripten_get_fullscreen_status(&fsce);
		if (fsce.isFullscreen == false)
			return true;
	}

	if (event->windowInnerWidth > 0 && event->windowInnerHeight > 0)
	{
		const double pixelRatio = emscripten_get_device_pixel_ratio();
		const int width = static_cast<int>(event->windowInnerWidth * pixelRatio);
		const int height = static_cast<int>(event->windowInnerHeight * pixelRatio);

	#ifdef WITH_GLFW
		EmscriptenFullscreenChangeEvent fsce;
		emscripten_get_fullscreen_status(&fsce);
		// Setting the window size equal to screen size on GLFW will only
		// request a fullscreen without changing the canvas size
		if (width == fsce.screenWidth && height == fsce.screenHeight)
			gfxDevice->setWindowSize(width + 1, height + 1);
	#endif
		gfxDevice->setWindowSize(width, height);
		theApplication().resizeScreenViewport(width, height);
	}

	return true;
}

EM_BOOL IGfxDevice::fullscreenchange_callback(int eventType, const EmscriptenFullscreenChangeEvent *event, void *userData)
{
	IGfxDevice *gfxDevice = reinterpret_cast<IGfxDevice *>(userData);
	gfxDevice->setFullscreen(event->isFullscreen);
	gfxDevice->scheduleMonitorsRefresh();

	// Restoring the fixed size after exiting fullscreen
	if (event->isFullscreen == false && gfxDevice->isResizable_ == false && gfxDevice->canvasWidth_ > 0)
	{
		const int width = gfxDevice->canvasWidth_;
		const int height = gfxDevice->canvasHeight_;
		gfxDevice->setWindowSize(width, height);
		theApplication().resizeScreenViewport(width, height);
	}

	return true;
}

EM_BOOL IGfxDevice::focus_callback(int eventType, const EmscriptenFocusEvent *event, void *userData)
{
	if (eventType == EMSCRIPTEN_EVENT_FOCUS)
		theApplication().setFocus(true);
	else if (eventType == EMSCRIPTEN_EVENT_BLUR)
		theApplication().setFocus(false);
	return true;
}

#endif

///////////////////////////////////////////////////////////
// STATIC DEFINITIONS
///////////////////////////////////////////////////////////

#ifdef __ANDROID__
const float IGfxDevice::DefaultDpi = 160.0f;
#else
const float IGfxDevice::DefaultDpi = 96.0f;
#endif

///////////////////////////////////////////////////////////
// CONSTRUCTORS AND DESTRUCTOR
///////////////////////////////////////////////////////////

IGfxDevice::IGfxDevice(const WindowMode &windowMode, const GLContextInfo &glContextInfo, const DisplayMode &displayMode)
    : width_(windowMode.width), height_(windowMode.height),
      drawableWidth_(windowMode.width), drawableHeight_(windowMode.height),
      isFullscreen_(windowMode.isFullscreen), isResizable_(windowMode.isResizable),
      glContextInfo_(glContextInfo), displayMode_(displayMode), numMonitors_(0),
#ifdef __EMSCRIPTEN__
      canvasWidth_(0), canvasHeight_(0), monitorsRefreshCountdown_(0),
#endif
      backendScalesWindowSize_(false), previousScalingFactor_(1.0f)
{
#ifdef __EMSCRIPTEN__
	EmscriptenFullscreenChangeEvent fsce;
	emscripten_get_fullscreen_status(&fsce);
	isFullscreen_ = fsce.isFullscreen;

	// A fixed size canvas needs a valid resolution, it follows the browser size otherwise
	if (width_ <= 0 || height_ <= 0)
		isResizable_ = true;

	if (isResizable_)
	{
		double cssWidth = 0.0;
		double cssHeight = 0.0;
		// Referring to the first element of type <canvas> in the DOM
		emscripten_get_element_css_size("#canvas", &cssWidth, &cssHeight);
		const double pixelRatio = emscripten_get_device_pixel_ratio();

		width_ = static_cast<int>(cssWidth * pixelRatio);
		height_ = static_cast<int>(cssHeight * pixelRatio);
		drawableWidth_ = width_;
		drawableHeight_ = height_;
	}
	else
	{
		canvasWidth_ = width_;
		canvasHeight_ = height_;
		emscripten_set_element_css_size("#canvas", canvasWidth_, canvasHeight_);
	}

	emscripten_set_resize_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, this, true, IGfxDevice::resize_callback);
	emscripten_set_fullscreenchange_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, this, true, IGfxDevice::fullscreenchange_callback);

	// GLFW does not seem to correctly handle Emscripten focus and blur events
	#ifdef WITH_GLFW
	emscripten_set_blur_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, true, IGfxDevice::focus_callback);
	emscripten_set_focus_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, true, IGfxDevice::focus_callback);
	#endif
#endif

	currentVideoMode_.width = width_;
	currentVideoMode_.height = height_;
	currentVideoMode_.refreshRate = 0.0f;
	currentVideoMode_.redBits = displayMode.redBits();
	currentVideoMode_.greenBits = displayMode.greenBits();
	currentVideoMode_.blueBits = displayMode.blueBits();
}

///////////////////////////////////////////////////////////
// PUBLIC FUNCTIONS
///////////////////////////////////////////////////////////

/*! \internal Having this method inlined does not seem to work correctly with Qt on Linux */
unsigned int IGfxDevice::numMonitors() const
{
	return numMonitors_;
}

const IGfxDevice::Monitor &IGfxDevice::monitor(unsigned int index) const
{
	ASSERT(index < numMonitors_);
	if (index >= numMonitors_)
		index = 0;
	return monitors_[index];
}

float IGfxDevice::windowScalingFactor() const
{
#ifdef __APPLE__
	const float factor = drawableWidth() / static_cast<float>(width());
#else
	const Vector2f &scale = monitor().scale;
	const float factor = (scale.x + scale.y) * 0.5f;
#endif

	return factor;
}

///////////////////////////////////////////////////////////
// PROTECTED FUNCTIONS
///////////////////////////////////////////////////////////

void IGfxDevice::initWindowScaling(const WindowMode &windowMode)
{
	updateMonitors();
	const float factor = windowScalingFactor();

#ifndef __EMSCRIPTEN__
	if (backendScalesWindowSize_ == false && windowMode.hasWindowScaling)
	{
	#if defined(WITH_QT5) || defined(WITH_QT6)
		setWindowSize(width_ * factor, height_ * factor);
	#else
		width_ *= factor;
		height_ *= factor;
	#endif
	}
#endif

	previousScalingFactor_ = factor;
}

void IGfxDevice::initGLViewport()
{
	GLViewport::initRect(0, 0, drawableWidth_, drawableHeight_);
}

void IGfxDevice::updateGLViewport()
{
	GLViewport::setRect(0, 0, drawableWidth_, drawableHeight_);
}

int IGfxDevice::containingMonitorIndex(int x, int y, int width, int height) const
{
	int index = -1;
	for (unsigned int i = 0; i < numMonitors_; i++)
	{
		const VideoMode &videoMode = currentVideoMode(i);
		const Recti surface(monitors_[i].position, Vector2i(videoMode.width, videoMode.height));

		const int windowPosX = (x != AppConfiguration::Window::IgnorePosition) ? x : monitors_[i].position.x;
		const int windowPosY = (y != AppConfiguration::Window::IgnorePosition) ? y : monitors_[i].position.y;
		const Vector2i windowCenter(windowPosX + width / 2, windowPosY + height / 2);

		if (surface.contains(windowCenter))
		{
			index = i;
			break;
		}
	}

	return index;
}

int IGfxDevice::containingMonitorIndex(int x, int y) const
{
	int index = -1;
	for (unsigned int i = 0; i < numMonitors_; i++)
	{
		const VideoMode &videoMode = currentVideoMode(i);
		const Recti surface(monitors_[i].position, Vector2i(videoMode.width, videoMode.height));
		if (surface.contains(x, y))
		{
			index = i;
			break;
		}
	}

	return index;
}

#ifdef __EMSCRIPTEN__
void IGfxDevice::updateCanvasSize()
{
	// In fullscreen the browser is in charge of the canvas size.
	// The browser can enter fullscreen before the flag of the device is updated.
	EmscriptenFullscreenChangeEvent fsce;
	emscripten_get_fullscreen_status(&fsce);
	if (isFullscreen_ || fsce.isFullscreen)
		return;

	if (isResizable_ == false)
	{
		// When the canvas is made fixed at run-time it keeps its visible size
		if (canvasWidth_ == 0)
		{
			double cssWidth = 0.0;
			double cssHeight = 0.0;
			emscripten_get_element_css_size("#canvas", &cssWidth, &cssHeight);
			const double pixelRatio = emscripten_get_device_pixel_ratio();

			// Unless the application has also requested a different resolution
			if (width_ == static_cast<int>(cssWidth * pixelRatio) && height_ == static_cast<int>(cssHeight * pixelRatio))
			{
				const int width = static_cast<int>(cssWidth);
				const int height = static_cast<int>(cssHeight);
				setWindowSize(width, height);
				theApplication().resizeScreenViewport(width, height);
			}
		}

		// The CSS size has to match the resolution or the content would be stretched
		if (canvasWidth_ != width_ || canvasHeight_ != height_)
		{
			canvasWidth_ = width_;
			canvasHeight_ = height_;
			emscripten_set_element_css_size("#canvas", canvasWidth_, canvasHeight_);
		}
	}
	else if (canvasWidth_ > 0)
	{
		// The canvas has been made resizable at run-time
		canvasWidth_ = 0;
		canvasHeight_ = 0;
		EM_ASM({
			Module.canvas.style.removeProperty("width");
			Module.canvas.style.removeProperty("height");
		});

		double cssWidth = 0.0;
		double cssHeight = 0.0;
		emscripten_get_element_css_size("#canvas", &cssWidth, &cssHeight);
		const double pixelRatio = emscripten_get_device_pixel_ratio();
		const int width = static_cast<int>(cssWidth * pixelRatio);
		const int height = static_cast<int>(cssHeight * pixelRatio);

		setWindowSize(width, height);
		theApplication().resizeScreenViewport(width, height);
	}
}

void IGfxDevice::scheduleMonitorsRefresh()
{
	// After a fullscreen/resize transition, the layout can keep settling its size for a few frames
	updateMonitors();
	monitorsRefreshCountdown_ = 30;
}
#endif

///////////////////////////////////////////////////////////
// PRIVATE FUNCTIONS
///////////////////////////////////////////////////////////

void IGfxDevice::setupGL()
{
	glDisable(GL_DITHER);
	GLBlending::setBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	GLDepthTest::enable();
}

void IGfxDevice::update()
{
	swapBuffers();

#ifdef __EMSCRIPTEN__
	updateCanvasSize();

	if (monitorsRefreshCountdown_ > 0)
	{
		updateMonitors();
		monitorsRefreshCountdown_--;
	}
#else
	// If the scenegraph is not enabled or not compiled,
	// the screen needs to be cleared at some point.
	#if defined(WITH_SCENEGRAPH)
	if (theApplication().appConfiguration().features.scenegraph == false)
	#endif
	{
	#if defined(WITH_QT5) || defined(WITH_QT6)
		GLClearColor::setColor(0.0f, 0.0f, 0.0f, 1.0f);
	#else
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
	#endif
	}
#endif
}

bool IGfxDevice::scaleWindowSize(bool windowScaling)
{
	const Monitor &windowMonitor = monitor();
	const float currentScalingFactor = (windowMonitor.scale.x + windowMonitor.scale.y) * 0.5f;
	const bool scalingFactorChanged = (currentScalingFactor != previousScalingFactor_);

#ifdef __EMSCRIPTEN__
	// A fixed size canvas keeps its resolution when the browser zoom level changes
	windowScaling = windowScaling && isResizable_;
#endif

#ifndef __APPLE__
	if (backendScalesWindowSize_ == false && isFullscreen_ == false && scalingFactorChanged && windowScaling)
	{
		const float ratio = currentScalingFactor / previousScalingFactor_;
		setWindowSize(width_ * ratio, height_ * ratio);
	}
#endif

	previousScalingFactor_ = currentScalingFactor;
	return scalingFactorChanged;
}

}

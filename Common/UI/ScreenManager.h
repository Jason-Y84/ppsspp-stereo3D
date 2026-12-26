#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <deque>
#include <unordered_map>
#include <vector>

#include "Common/Common.h"
#include "Common/GPU/thin3d.h"
#include "Common/Input/InputState.h"
#include "Common/Math/geom2d.h"
#include "Common/System/System.h"
#include "Common/UI/Screen.h"

class Screen;
class UIContext;


/*
class Transition {
public:
	Transition() = default;
};
*/

enum {
	LAYER_TRANSPARENT = 2,
};

class ScreenManager {
public:
	virtual ~ScreenManager();

	// Replaces the whole stack with the screen, at the start of the next frame.
	void switchScreen(Screen *screen);
	void ProcessScreenSwitches();
	void ProcessInputEvent(const QueuedEvent &event);
	void Update();

	void setUIContext(UIContext *context) { uiContext_ = context; }
	UIContext *getUIContext() { return uiContext_; }
	Draw::DrawContext *getDrawContext() { return draw_; }

	ScreenRenderFlags Render(std::function<void()> afterPreRender);
	void resized();
	void shutdown();

	// Stereoscopic output draws the UI once per eye, each laid out for one eye's part of the output. The
	// platform layer passes the part of the screen each eye gets (in dp, normally two halves of the game
	// picture); 1 view is the normal full-screen case. With keepEyeAspect, that part holds the whole picture
	// at its width and the UI goes in the same shape rather than filling it; cardboard sets this, since its
	// eyes are tall rectangles holding a letterboxed picture.
	void SetUIStereoViews(int views, const Bounds &view0, const Bounds &view1, bool keepEyeAspect) {
		uiStereoViews_ = views;
		uiViewBounds_[0] = view0;
		uiViewBounds_[1] = view1;
		uiViewKeepAspect_ = keepEyeAspect;
	}
	int UIStereoViews() const { return uiStereoViews_; }
	// The rect the game picture is drawn in, in dp. The UI is laid out on it, and touch is mapped back
	// through it, so a tap lands where it would with no stereo: a display that combines the two eyes (a
	// lenticular screen, a headset) shows the menus in that same place.
	void SetUIPictureBounds(const Bounds &picture) { uiPictureBounds_ = picture; }
	const Bounds &GetUIViewBounds(int view) const { return uiViewBounds_[view]; }
	// An anaglyph output combines the eyes into one picture, so its two views are the same area and only
	// the colour channels and the small parallax shift differ. Set with the views, and only then used.
	void SetUIAnaglyph(bool anaglyph) { uiAnaglyph_ = anaglyph; }
	bool UIAnaglyph() const { return uiAnaglyph_; }
	// Sets up the bounds, scissor and projection of one UI view. Draw the UI between this and EndUIView,
	// which puts the full-output state back.
	void BeginUIView(int view);
	void EndUIView();
	// The part of one view the UI is drawn in, and the space touch comes back in when it lands there.
	Bounds UIViewContent(int view) const;

	void deviceLost();
	void deviceRestored(Draw::DrawContext *draw);

	// Push a dialog box in front. Currently 1-level only.
	void push(Screen *screen, int layerFlags = 0);

	// Recreate all views
	void RecreateAllViews();

	// Pops the dialog away.
	void finishDialog(Screen *dialog, DialogResult result = DR_OK);
	Screen *dialogParent(const Screen *dialog) const;
	// True if the screen is in the stack, with something (like a popup) on top of it.
	bool HasScreenAbove(const Screen *screen) const;

	void sendMessage(UIMessage message, const char *value);

	const Screen *topScreen() const {
		return stack_.empty() ? nullptr : stack_.back().screen;
	}
	Screen *topScreen() {
		return stack_.empty() ? nullptr : stack_.back().screen;
	}

	void cancelScreensAbove(Screen *screen);

	void getFocusPosition(float &x, float &y, float &z);

	// Will delete any existing overlay screen.
	void SetBackgroundOverlayScreens(Screen *backgroundScreen, Screen *overlayScreen);

	InputMode PassInputToMapper() const {
		return passInputToMapper_;
	}

	// Safe to call from any thread. Updated once per frame.
	bool IsTopScreenTopLevel() const {
		return topIsTopLevel_;
	}

	// Secondary outputs. Call these on the render thread, between frames. The swapchains are recreated
	// after a lost device, so the surface in desc has to stay valid until RemoveOutput.
	void AddOutput(int id, OutputRole role, const Draw::SwapchainDesc &desc);
	void ResizeOutput(int id, int width, int height);
	void RemoveOutput(int id);
	// nullptr if there's no output with the role, or it has no swapchain right now.
	const OutputDisplay *FindOutput(OutputRole role) const;

private:
	void pop();
	void switchToNext();
	void processFinishDialog();

	UIContext *uiContext_ = nullptr;
	Draw::DrawContext *draw_ = nullptr;
	int uiStereoViews_ = 1;
	Bounds uiViewBounds_[2];
	Bounds uiPictureBounds_;
	// The view that had the focus when a dialog opened. A dialog drops the focus, and the screen below
	// would then focus its first row instead of the one the dialog was opened from.
	UI::View *focusBeforeDialog_ = nullptr;
	bool uiViewKeepAspect_ = false;
	bool uiAnaglyph_ = false;

	const Screen *dialogFinished_ = nullptr;
	DialogResult dialogResult_{};

	Screen *backgroundScreen_ = nullptr;
	Screen *overlayScreen_ = nullptr;

	Screen *cancelScreensAbove_ = nullptr;

	struct Layer {
		Screen *screen;
		int flags;  // From LAYER_ enum above
		UI::View *focusedView;  // TODO: save focus here. Going for quick solution now to reset focus.
	};

	// Dialog stack. These are shown "on top" of base screens and the Android back button works as expected.
	// Used for options, in-game menus and other things you expect to be able to back out from onto something.
	std::vector<Layer> stack_;
	std::vector<Layer> nextStack_;

	std::unordered_map<int64_t, int> lastAxis_;

	struct Output {
		OutputDisplay display;
		Draw::SwapchainDesc desc;
	};
	std::vector<Output> outputs_;
	bool deviceLost_ = false;

	std::atomic<InputMode> passInputToMapper_{InputMode::None};
	std::atomic<bool> topIsTopLevel_{false};
};

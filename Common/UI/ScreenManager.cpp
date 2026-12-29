#include <cmath>

#include "Common/System/Display.h"
#include "Common/System/System.h"
#include "Common/Data/Collections/TinySet.h"
#include "Common/UI/ScreenManager.h"
#include "Common/UI/Context.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/UI/Root.h"
#include "Common/UI/View.h"
#include "Common/UI/UI.h"
#include "Common/UI/ScrollView.h"
#include "Common/GPU/thin3d.h"
#include "Common/TimeUtil.h"
#include "Core/Config.h"
#include "GPU/Common/PresentationCommon.h"

// Where one eye's copy of the UI goes. An eye is a tall rectangle, so the whole layout goes in at the eye's
// width, scaled by one factor for both axes, and what is left over is the bars above and below it. Filling
// the eye's height as well would need a different factor per axis, which stretches every glyph.
static Bounds FitLayoutIntoEye(const Bounds &eye) {
	const float scale = eye.w / (float)g_display.dp_xres;
	const float height = g_display.dp_yres * scale;
	return Bounds(eye.x, eye.y + (eye.h - height) * 0.5f, eye.w, height);
}

Bounds ScreenManager::UIViewContent(int view) const {
	const Bounds &eye = uiViewBounds_[view];
	return uiViewKeepAspect_ ? FitLayoutIntoEye(eye) : eye;
}

ScreenManager::~ScreenManager() {
	shutdown();
}

void ScreenManager::switchScreen(Screen *screen) {
	if (!screen) {
		ERROR_LOG(Log::UI, "Can't switch to empty screen");
		return;
	}

	INFO_LOG(Log::UI, "ScreenManager::switchScreen('%s')", screen->tag());

	if (!nextStack_.empty() && screen == nextStack_.front().screen) {
		ERROR_LOG(Log::UI, "Already switching to this screen");
		return;
	}

	if (!nextStack_.empty()) {
		for (int i = 0; i < nextStack_.size(); i++) {
			INFO_LOG(Log::UI, "NextStack contents[%d].screen->tag(): '%s'", i, nextStack_[i].screen->tag());
		}

		ERROR_LOG(Log::UI, "Already had a nextStack_! Asynchronous open while doing something? Deleting the new screen.");
		delete screen;
		return;
	}
	if (screen == nullptr) {
		WARN_LOG(Log::UI, "Switching to a zero screen, this can't be good");
	}
	if (stack_.empty() || screen != stack_.back().screen) {
		if (screen) {
			screen->setScreenManager(this);
		}
		nextStack_.push_back({screen, 0});
	}
}

void ScreenManager::cancelScreensAbove(Screen *screen) {
	bool found = false;
	for (int i = 0; i < stack_.size(); i++) {
		if (stack_[i].screen == screen) {
			found = true;
		}
	}

	if (found) {
		cancelScreensAbove_ = screen;
	}
}

void ScreenManager::ProcessScreenSwitches() {
	if (cancelScreensAbove_) {
		bool found = false;
		for (int i = (int)stack_.size() - 1; i >= 0; i--) {
			if (stack_[i].screen == cancelScreensAbove_) {
				break;
			}
			Layer temp = stack_.back();
			stack_.pop_back();
			delete temp.screen;
		}
		cancelScreensAbove_ = nullptr;
	}

	if (!nextStack_.empty()) {
		switchToNext();
	}
}

void ScreenManager::ProcessInputEvent(const QueuedEvent &event) {
	switch (event.type) {
	case QueuedEventType::TOUCH:
	{
		TouchInput touch = event.touch;
		// Each copy holds the whole UI, squeezed or fitted into its eye, so a touch is mapped through the
		// copy it landed in. That puts it on the item it looks like it is on, whichever eye is showing it,
		// and it holds whether the pair fills the screen or is letterboxed into two 16:9 pictures.
		if (uiStereoViews_ > 1 && !(touch.flags & TouchInputFlags::RELEASE_ALL)) {
			int view = 0;
			for (int i = uiStereoViews_ - 1; i >= 0; i--) {
				const Bounds &eye = uiViewBounds_[i];
				if (touch.x >= eye.x && touch.x < eye.x + eye.w && touch.y >= eye.y && touch.y < eye.y + eye.h) {
					view = i;
					break;
				}
			}
			const Bounds content = UIViewContent(view);
			if (content.w > 1.0f && content.h > 1.0f) {
				touch.x = (touch.x - content.x) * g_display.dp_xres / content.w;
				touch.y = (touch.y - content.y) * g_display.dp_yres / content.h;
			}
		}
		// Send release all events to every screen layer.
		if (touch.flags & TouchInputFlags::RELEASE_ALL) {
			for (auto &layer : stack_) {
				Screen *screen = layer.screen;
				layer.screen->touch(screen->transformTouch(touch));
			}
		} else if (!stack_.empty()) {
			// Let the overlay know about touch-downs, to be able to dismiss popups.
			bool skip = false;
			if (overlayScreen_ && (touch.flags & TouchInputFlags::DOWN)) {
				skip = overlayScreen_->touch(overlayScreen_->transformTouch(touch));
			}
			if (!skip) {
				Screen *screen = stack_.back().screen;
				stack_.back().screen->touch(screen->transformTouch(touch));
			}
		}
		break;
	}
	case QueuedEventType::KEY:
	{
		const KeyInput &key = event.key;
		// Send key up to every screen layer, to avoid stuck keys. A press and release in one (iOS's back swipe,
		// the mouse wheel) is a press only for the top one, or every dialog below would act on it too.
		if (key.flags & KeyInputFlags::UP) {
			KeyInput upOnly = key;
			upOnly.flags &= ~KeyInputFlags::DOWN;
			for (size_t i = 0; i < stack_.size(); i++) {
				stack_[i].screen->key(i == stack_.size() - 1 ? key : upOnly);
			}
		} else if (!stack_.empty()) {
			stack_.back().screen->key(key);
		}
		break;
	}
	case QueuedEventType::AXIS:
	{
		const AxisInput &axis = event.axis;
		if (!stack_.empty()) {
			stack_.back().screen->axis(axis);
		}
		break;
	}
	default:
		ERROR_LOG(Log::UI, "Unknown queued event type: %d", (int)event.type);
		break;
	}
}

void ScreenManager::Update() {
	if (overlayScreen_) {
		// NOTE: This is not a full UIScreen update, to avoid double global event processing.
		overlayScreen_->update();
	}

	bool topLevel = false;
	if (!stack_.empty()) {
		Screen *backScreen = stack_.back().screen;
		backScreen->update();
		passInputToMapper_ = backScreen->PassInputToMapper();
		topLevel = backScreen->isTopLevel();
	}
	if (topIsTopLevel_.exchange(topLevel) != topLevel) {
		System_Notify(SystemNotification::TOP_LEVEL_CHANGED);
	}
}

void ScreenManager::switchToNext() {
	if (nextStack_.empty()) {
		ERROR_LOG(Log::System, "switchToNext: No nextStack_!");
		return;
	}

	// Replaces the whole stack. Most callers switch from a dialog (Play on the game screen, the store,
	// installers), and replacing only the top left the screens below alive, like one more MainScreen
	// under every game launched that way.
	std::vector<Layer> old = std::move(stack_);
	stack_.clear();
	if (!old.empty()) {
		old.back().screen->focusChanged(ScreenFocusChange::FOCUS_LOST_TOP);
	}
	stack_.push_back(nextStack_.front());
	nextStack_.front().screen->focusChanged(ScreenFocusChange::FOCUS_BECAME_TOP);
	for (auto iter = old.rbegin(); iter != old.rend(); ++iter) {
		delete iter->screen;
	}
	UI::SetFocusedView(nullptr, UI::FocusFlags::CAUSE_SCREEN_CHANGE);

	// When will this ever happen? Should handle focus here too?
	for (size_t i = 1; i < nextStack_.size(); ++i) {
		stack_.push_back(nextStack_[i]);
	}
	nextStack_.clear();
}

void ScreenManager::deviceLost() {
	for (auto &iter : stack_)
		iter.screen->deviceLost();
	for (Output &output : outputs_) {
		if (output.display.swapchain) {
			draw_->DestroySwapchain(output.display.swapchain);
			output.display.swapchain = nullptr;
		}
	}
	// Outputs added before the device is restored get their swapchains then.
	deviceLost_ = true;
}

void ScreenManager::deviceRestored(Draw::DrawContext *draw) {
	draw_ = draw;
	deviceLost_ = false;
	for (auto &iter : stack_)
		iter.screen->deviceRestored(draw);
	for (Output &output : outputs_) {
		std::string error;
		output.display.swapchain = draw_->CreateSwapchain(output.desc, &error);
		if (!output.display.swapchain) {
			ERROR_LOG(Log::G3D, "Failed to recreate the swapchain for output %d: %s", output.display.id, error.c_str());
		}
	}
}

void ScreenManager::AddOutput(int id, OutputRole role, const Draw::SwapchainDesc &desc) {
	Output output{};
	output.display.id = id;
	output.display.role = role;
	output.desc = desc;
	if (draw_ && !deviceLost_) {
		std::string error;
		output.display.swapchain = draw_->CreateSwapchain(desc, &error);
		if (!output.display.swapchain) {
			ERROR_LOG(Log::G3D, "Failed to create the swapchain for output %d: %s", id, error.c_str());
		}
	}
	INFO_LOG(Log::G3D, "Added output %d (%dx%d)", id, desc.width, desc.height);
	outputs_.push_back(output);
}

void ScreenManager::ResizeOutput(int id, int width, int height) {
	for (Output &output : outputs_) {
		if (output.display.id == id) {
			output.desc.width = width;
			output.desc.height = height;
			if (output.display.swapchain) {
				draw_->ResizeSwapchain(output.display.swapchain, width, height);
			}
		}
	}
}

void ScreenManager::RemoveOutput(int id) {
	for (auto iter = outputs_.begin(); iter != outputs_.end(); ++iter) {
		if (iter->display.id == id) {
			if (iter->display.swapchain) {
				draw_->DestroySwapchain(iter->display.swapchain);
			}
			outputs_.erase(iter);
			INFO_LOG(Log::G3D, "Removed output %d", id);
			return;
		}
	}
}

const OutputDisplay *ScreenManager::FindOutput(OutputRole role) const {
	for (const Output &output : outputs_) {
		if (output.display.role == role && output.display.swapchain) {
			return &output.display;
		}
	}
	return nullptr;
}

void ScreenManager::resized() {
	INFO_LOG(Log::UI, "ScreenManager::resized(g_display.dp_xres/dp_yres: %dx%d)", g_display.dp_xres, g_display.dp_yres);
	// Have to notify the whole stack, otherwise there will be problems when going back
	// to non-top screens.
	for (auto &layer : stack_) {
		layer.screen->resized();
	}
}

void ScreenManager::BeginUIView(int view) {
	_assert_(view >= 0 && view < uiStereoViews_);
	const Bounds content = UIViewContent(view);

	uiContext_->SetViewRect(Bounds(content.x * g_display.pixel_in_dps_x, content.y * g_display.pixel_in_dps_y,
		content.w * g_display.pixel_in_dps_x, content.h * g_display.pixel_in_dps_y));

	// Laid out as on the phone, with the same shape, then moved into this eye. The placement happens in dp,
	// ahead of the projection and the display rotation.
	Lin::Matrix4x4 toEye;
	toEye.setIdentity();
	toEye.translateAndScale(Lin::Vec3(content.x, content.y, 0.0f),
		Lin::Vec3(content.w / (float)g_display.dp_xres, content.h / (float)g_display.dp_yres, 1.0f));
	uiContext_->Draw()->PushDrawMatrix(toEye * ComputeOrthoMatrix((float)g_display.dp_xres, (float)g_display.dp_yres, draw_->GetDeviceCaps().coordConvention));
}

void ScreenManager::EndUIView() {
	// Anything still queued was built for this eye's matrix and scissor.
	uiContext_->Flush();
	uiContext_->Draw()->PopDrawMatrix();
	uiContext_->SetViewRect(Bounds());
}

ScreenRenderFlags ScreenManager::Render(std::function<void()> afterPreRender) {
	using namespace Draw;

	ScreenRenderFlags flags = ScreenRenderFlags::NONE;

	// First, go through the whole stack and have every screen render any non-backbuffer render passes.
	// In EmuScreen, this might result in running emulation.
	for (size_t i = 0; i < stack_.size(); i++) {
		const auto &layer = stack_[i];
		ScreenRenderMode mode = ScreenRenderMode::DEFAULT;
		if (i == stack_.size() - 1) {
			mode |= ScreenRenderMode::TOP;
		}
		flags |= layer.screen->PreRender(mode);
	}

	afterPreRender();

	// Collect the screens that draw, top first, so that both the backbuffer pass and the secondary
	// outputs use one list. The last one pushed is the background screen, normally the game screen.
	TinySet<Screen *, 6> layers;
	Screen *foundBackgroundScreen = nullptr;
	// The screen that can be background because it draws the game, which render() would draw again on an
	// output. The other background screen (the menus' animated background) has to be rendered there.
	bool backgroundIsGame = false;
	if (!stack_.empty()) {
		auto iter = stack_.end();
		Screen *coveringScreen = nullptr;
		bool first = true;

		do {
			--iter;
			ScreenRenderRole role = iter->screen->renderRole(first);
			if (!foundBackgroundScreen && (role & ScreenRenderRole::CAN_BE_BACKGROUND)) {
				// There still might be a screen that wants to be background - generally the EmuScreen if present.
				layers.push_back(iter->screen);
				foundBackgroundScreen = iter->screen;
				backgroundIsGame = true;
			} else if (!coveringScreen) {
				layers.push_back(iter->screen);
			}
			if (iter->flags != LAYER_TRANSPARENT) {
				coveringScreen = iter->screen;
			}
			first = false;
			if (role & ScreenRenderRole::MUST_BE_FIRST) {
				break;
			}
		} while (iter != stack_.begin());

		if (backgroundScreen_ && !foundBackgroundScreen) {
			layers.push_back(backgroundScreen_);
			foundBackgroundScreen = backgroundScreen_;
		}
	}

	// Secondary outputs. The topmost screen with something for one draws it, then the background screen.
	UIContext *ui = getUIContext();
	for (const Output &output : outputs_) {
		Draw::Swapchain *swapchain = output.display.swapchain;
		if (!swapchain) {
			continue;
		}
		draw_->BindFramebufferAsRenderTarget(swapchain, {RPAction::CLEAR, RPAction::CLEAR, RPAction::CLEAR}, "Output");
		// The swapchain's own size, which is what the presentation draws into. The framebuffer query can
		// answer with the primary's size instead, and every eye rectangle then becomes a fraction of the
		// real output, which shows as a small menu squeezed into one corner.
		const int w = (int)output.desc.width;
		const int h = (int)output.desc.height;
		int fbW, fbH;
		draw_->GetFramebufferDimensions(swapchain, &fbW, &fbH);
		INFO_LOG(Log::G3D, "Output %d UI: desc %dx%d, framebuffer %dx%d, primary %dx%d, dpi %.2fx%.2f, rotation %d",
			output.display.id, w, h, fbW, fbH, g_display.pixel_xres, g_display.pixel_yres,
			g_display.dpi_scale_x, g_display.dpi_scale_y, (int)g_display.rotation);
		// Only with a render target bound, since it sets the scissor. That's to the primary's size, so ours goes after.
		ui->BeginFrame();
		ui->SetOutputPixelSize(w, h);
		draw_->SetViewport(Draw::Viewport{0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f});
		draw_->SetScissorRect(0, 0, w, h);

		// Lay the UI out the way it is on the phone, in the phone's dps: dialogs are a fixed number of dps
		// wide, so laying them out in the output's own dps (its pixels times the phone's dpi scale) made
		// them a small fraction of the output. The viewport below does the scaling into each eye.
		const float dpWidth = g_display.dp_xres;
		const float dpHeight = g_display.dp_yres;
		const Bounds primaryBounds = ui->GetBounds();
		ui->SetBounds(Bounds(0, 0, dpWidth, dpHeight));
		ui->Draw()->PushDrawMatrix(ComputeOrthoMatrix(dpWidth, dpHeight, draw_->GetDeviceCaps().coordConvention, false));
		bool drawn = false;
		Screen *pictureScreen = nullptr;
		for (auto iter = stack_.rbegin(); iter != stack_.rend(); ++iter) {
			if (iter->screen->renderOutput(output.display)) {
				pictureScreen = iter->screen;
				drawn = true;
				break;
			}
		}
		if (!drawn && backgroundScreen_) {
			if (backgroundScreen_->renderOutput(output.display)) {
				pictureScreen = backgroundScreen_;
			}
		}
		ui->Flush();
		ui_draw2d.Flush();

		// Whatever covers the game (the pause menu, a dialog, the settings) goes here too. The viewport
		// does the squeeze: the UI is laid out over the whole output and the GPU maps that into this
		// eye's half, so the glasses put it back at the size it has on the phone. The game image
		// underneath is the frame drawn above. The game screen's own UI stays on the phone: its touch
		// controls and OSD have no place over the picture in the glasses.
		// Only the game screen is left out: it has no menu content, and render() would draw the picture a
		// second time. The menus' own background screen is one of the layers and has to be drawn, or the
		// glasses show the menus over nothing but the game.
		const int menuScreens = (int)layers.size() - (backgroundIsGame ? 1 : 0);
		if (menuScreens > 0) {
			// The game picture is only split into halves when the stereo shader puts one eye in each, so the
			// menu follows it. A combining shader (anaglyph) leaves one picture for both eyes and keeps a
			// single menu over it.
			const int eyes = g_Config.bStereoRendering && GetStereoOutputLayout() != StereoOutputLayout::None ? 2 : 1;
			INFO_LOG(Log::G3D, "Output %d menu: %d screen(s), %d eye(s) in %dx%d, dp %.0fx%.0f",
				output.display.id, menuScreens, eyes, w, h, dpWidth, dpHeight);
			// Rendering the same screens twice in one frame must not share UI state: the second draw saw a
			// different result from the first, which means the screens keep per-frame state. Each eye gets a
			// fresh UI frame.
			const float eyeWidthDp = dpWidth / eyes;
			for (int eye = 0; eye < eyes; eye++) {
				// A viewport set on this output doesn't reach the UI's draws, so the squeeze has to be in the
				// matrix: lay the UI out as on the phone, then scale it to this eye's width and move it to its
				// part of the output. translateAndScale puts the scale on the diagonal and the translation in
				// the last row, which is scale-then-translate for these matrices.
				Lin::Matrix4x4 toEye;
				toEye.setIdentity();
				if (eyes > 1) {
					toEye.translateAndScale(Lin::Vec3(eye * eyeWidthDp, 0.0f, 0.0f), Lin::Vec3(1.0f / eyes, 1.0f, 1.0f));
				}

				ui->BeginFrame();
				// The scissor is computed from this rect, in the primary's pixels, so it has to describe the
				// same squeeze as the matrix above. Left at the whole output, every scissor a screen pushes
				// (a scroll view, a panel) lands at twice the x the geometry does, and what it clips goes
				// missing: the left eye lost the right of the menu, the right eye the left of it.
				ui->SetViewRect(Bounds(eye * eyeWidthDp * g_display.pixel_in_dps_x, 0.0f,
					eyeWidthDp * g_display.pixel_in_dps_x, (float)g_display.pixel_yres));
				ui->SetOutputPixelSize(w, h);
				ui->SetBounds(Bounds(0, 0, dpWidth, dpHeight));
				ui->Draw()->PushDrawMatrix(toEye * ComputeOrthoMatrix(dpWidth, dpHeight, draw_->GetDeviceCaps().coordConvention, false));
				// The game screen's veil over its own picture, which its render() draws on the phone. It has
				// to be under the menu screens here, and inside this eye's matrix like everything else.
				if (pictureScreen) {
					pictureScreen->renderOutputOverlay(output.display);
				}
				for (int i = menuScreens - 1; i >= 0; i--) {
					layers[i]->render(i == 0 ? ScreenRenderMode::TOP : ScreenRenderMode::BEHIND);
				}
				ui->Flush();
				// The untextured buffer (backgrounds, panel fills, separators) is global and separate, and
				// UIContext::Flush() doesn't touch it. Left queued, it's drawn later under another matrix.
				ui_draw2d.Flush();
				ui->Draw()->PopDrawMatrix();
			}
			// Back to the whole output. A view rect left at one eye would clip the phone to that half,
			// since the main pass below starts from the state left here.
			ui->SetViewRect(Bounds());
			draw_->SetScissorRect(0, 0, w, h);
		}
		ui->Draw()->PopDrawMatrix();
		ui->SetBounds(primaryBounds);
	}

	// Now, start the final render pass. This is now the ONLY place where binding the backbuffer is allowed.
	draw_->BindFramebufferAsRenderTarget(draw_->GetPrimarySwapchain(), {RPAction::CLEAR, RPAction::CLEAR, RPAction::CLEAR}, "BackBuffer");
	getUIContext()->BeginFrame();
	getUIContext()->SetOutputPixelSize(0, 0);

	const Draw::Viewport viewport{0.0f, 0.0f, (float)g_display.pixel_xres, (float)g_display.pixel_yres, 0.0f, 1.0f};
	draw_->SetViewport(viewport);
	draw_->SetScissorRect(0, 0, g_display.pixel_xres, g_display.pixel_yres);
	draw_->SetTargetSize(g_display.pixel_xres, g_display.pixel_yres);

	if (!stack_.empty()) {
		// An anaglyph output is looked at through colour filters, so everything drawn here goes through the
		// same colour split the game gets: the menus then look like the picture instead of being pasted over
		// it in plain colours. They stay where they are, at the depth of the screen, as they should.
		getUIContext()->SetAnaglyphUI(uiAnaglyph_);

		// The menu screens squeeze themselves into each eye, but the background screen is a plain
		// full-screen image drawn once, so it spanned both eyes. Give it the same squeeze, one copy per
		// eye, before the screens above it.
		const bool splitBackground = uiStereoViews_ > 1 && backgroundScreen_ != nullptr;
		if (splitBackground) {
			for (int view = 0; view < uiStereoViews_; view++) {
				BeginUIView(view);
				flags |= backgroundScreen_->render(ScreenRenderMode::FIRST);
				EndUIView();
			}
		}

		// OK, now we iterate backwards over our little pile of collected screens.
		for (int i = (int)layers.size() - 1; i >= 0; i--) {
			if (splitBackground && layers[i] == backgroundScreen_) {
				continue;
			}
			ScreenRenderMode mode = ScreenRenderMode::DEFAULT;
			if (i == (int)layers.size() - 1) {
				// Bottom.
				mode = ScreenRenderMode::FIRST;
				if (i == 0) {
					mode |= ScreenRenderMode::TOP;
				}
			} else if (i == 0) {
				mode = ScreenRenderMode::TOP;
			} else {
				mode = ScreenRenderMode::BEHIND;
			}
			flags |= layers[i]->render(mode);
		}

		if (overlayScreen_) {
			// It doesn't care about mode.
			flags |= overlayScreen_->render(ScreenRenderMode::TOP);
		}

		getUIContext()->Flush();

		if (uiAnaglyph_) {
			// Anything drawn after this, like the mouse cursor, is not part of the menus.
			getUIContext()->SetAnaglyphUI(false);
			getUIContext()->Begin();
		}
	} else {
		ERROR_LOG(Log::UI, "No current screen!");
	}

	processFinishDialog();
	return flags;
}

void ScreenManager::getFocusPosition(float &x, float &y, float &z) {
	UI::ScrollView::GetLastScrollPosition(x, y);

	UI::View *v = UI::GetFocusedView();
	x += v ? v->GetBounds().x : 0;
	y += v ? v->GetBounds().y : 0;
	z = stack_.size();
}

void ScreenManager::sendMessage(UIMessage message, const char *value) {
	if (message == UIMessage::RECREATE_VIEWS) {
		RecreateAllViews();
	}
	if (backgroundScreen_) {
		backgroundScreen_->sendMessage(message, value);
	}

	// NOTE: Changed this to send the message to all screens, instead of just the top one,
	// to allow EmuScreen to receive messages from popup menus. Hope this didn't break anything..
	// NOTE: We do not use the iterator solution here, because the screen array may change by sendMessage!
	// Although if it does, that's very bad.
	// We also pick out the stack size before, so we don't get infinite growth if a screen is pushed from the handler.
	// We probably should delay pushes, though...
	const size_t stack_size = stack_.size();
	for (int i = 0; i < stack_size; i++) {
		if (stack_[i].screen) {
			stack_[i].screen->sendMessage(message, value);
		}
	}
}

void ScreenManager::shutdown() {
	for (const auto &layer : stack_)
		delete layer.screen;
	stack_.clear();
	for (const auto &layer : nextStack_)
		delete layer.screen;
	nextStack_.clear();
	delete overlayScreen_;
	overlayScreen_ = nullptr;
	delete backgroundScreen_;
	backgroundScreen_ = nullptr;
}

void ScreenManager::push(Screen *screen, int layerFlags) {
	screen->setScreenManager(this);
	if (screen->isTransparent()) {
		layerFlags |= LAYER_TRANSPARENT;
	}

	// A transparent layer is a dialog: it takes the focus while it is open, so remember where the focus
	// was and hand it back to the screen below when the dialog closes.
	if (!stack_.empty() && (layerFlags & LAYER_TRANSPARENT)) {
		focusBeforeDialog_ = UI::GetFocusedView();
	}
	// Release touches and unfocus.
	UI::SetFocusedView(nullptr, UI::FocusFlags::CAUSE_SCREEN_CHANGE);

	Layer layer = {screen, layerFlags};

	if (!stack_.empty()) {
		stack_.back().screen->focusChanged(ScreenFocusChange::FOCUS_LOST_TOP);
	}

	if (nextStack_.empty()) {
		layer.screen->focusChanged(ScreenFocusChange::FOCUS_BECAME_TOP);
		stack_.push_back(layer);
	} else {
		nextStack_.push_back(layer);
	}
}

void ScreenManager::pop() {
	if (!stack_.empty()) {
		stack_.back().screen->focusChanged(ScreenFocusChange::FOCUS_LOST_TOP);

		delete stack_.back().screen;
		stack_.pop_back();

		if (!stack_.empty()) {
			stack_.back().screen->focusChanged(ScreenFocusChange::FOCUS_LOST_TOP);
		}
	} else {
		ERROR_LOG(Log::UI, "Can't pop when stack empty");
	}
}

void ScreenManager::RecreateAllViews() {
	for (auto &layer : stack_) {
		layer.screen->RecreateViews();
	}
}

void ScreenManager::finishDialog(Screen *dialog, DialogResult result) {
	if (stack_.empty()) {
		ERROR_LOG(Log::UI, "Must be in a dialog to finishDialog");
		return;
	}
	if (dialog != stack_.back().screen) {
		ERROR_LOG(Log::UI, "Wrong dialog being finished!");
		return;
	}
	dialog->onFinish(result);
	dialogFinished_ = dialog;
	dialogResult_ = result;
}

bool ScreenManager::HasScreenAbove(const Screen *screen) const {
	for (size_t i = 0; i + 1 < stack_.size(); ++i) {
		if (stack_[i].screen == screen) {
			return true;
		}
	}
	return false;
}

Screen *ScreenManager::dialogParent(const Screen *dialog) const {
	for (size_t i = 1; i < stack_.size(); ++i) {
		if (stack_[i].screen == dialog) {
			// The previous screen was the caller (not necessarily the topmost.)
			return stack_[i - 1].screen;
		}
	}

	return nullptr;
}

void ScreenManager::processFinishDialog() {
	// The caller's dialogFinished() can finish the caller too, which sets dialogFinished_ again. So take it
	// out first (or we'd delete the caller while it's still in the stack) and loop to process the new one.
	while (dialogFinished_) {
		const Screen *finished = dialogFinished_;
		const DialogResult result = dialogResult_;
		dialogFinished_ = nullptr;

		// Another dialog may have been pushed before the render, so search for it.
		Screen *caller = dialogParent(finished);
		bool erased = false;
		for (size_t i = 0; i < stack_.size(); ++i) {
			if (stack_[i].screen == finished) {
				// It was on top when it finished, so popups above it were opened after that (a tap queued in the
				// same frame as Back). Their callbacks point at it, so they go with it.
				while (i + 1 < stack_.size() && (stack_[i + 1].flags & LAYER_TRANSPARENT)) {
					WARN_LOG(Log::UI, "Closing a popup opened by a screen that had already finished");
					delete stack_[i + 1].screen;
					stack_.erase(stack_.begin() + i + 1);
				}
				stack_[i].screen->focusChanged(ScreenFocusChange::FOCUS_LOST_TOP);
				stack_.erase(stack_.begin() + i);
				erased = true;
			}
		}

		if (erased && !stack_.empty()) {
			stack_.back().screen->focusChanged(ScreenFocusChange::FOCUS_BECAME_TOP);
		}
		if (focusBeforeDialog_) {
			if (erased && !stack_.empty()) {
				UI::SetFocusedView(focusBeforeDialog_, UI::FocusFlags::CAUSE_SCREEN_CHANGE);
			}
			focusBeforeDialog_ = nullptr;
		}

		if (!caller) {
			ERROR_LOG(Log::UI, "ERROR: no top screen when finishing dialog");
		} else if (caller != topScreen()) {
			// The caller may get confused if we call dialogFinished() now.
			WARN_LOG(Log::UI, "Skipping non-top dialog when finishing dialog.");
		} else {
			caller->dialogFinished(finished, result);
		}
		delete finished;
	}
}

void ScreenManager::SetBackgroundOverlayScreens(Screen *backgroundScreen, Screen *overlayScreen) {
	delete backgroundScreen_;
	backgroundScreen_ = backgroundScreen;
	backgroundScreen_->setScreenManager(this);

	delete overlayScreen_;
	overlayScreen_ = overlayScreen;
	overlayScreen_->setScreenManager(this);
}

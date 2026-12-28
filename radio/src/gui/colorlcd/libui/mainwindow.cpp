#ifdef LIVE_RENDER_PROBE
#include "render_probe.h"
#endif
/*
 * Copyright (C) EdgeTX
 *
 * Based on code named
 *   libopenui - https://github.com/opentx/libopenui
 *
 * License GPLv2: http://www.gnu.org/licenses/gpl-2.0.html
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include "mainwindow.h"
#include "../panel_damage.h"

#include "board.h"
#include "debug.h"
#include "edgetx.h"
#include "keyboard_base.h"
#include "layout.h"
#include "LvglWrapper.h"
#include "etx_lv_theme.h"
#include "view_main.h"

#include "os/sleep.h"
#include "os/time.h"
#include "sdcard.h"

MainWindow* MainWindow::_instance = nullptr;

MainWindow* MainWindow::instance()
{
  if (!_instance) _instance = new MainWindow();
  return _instance;
}

MainWindow::MainWindow() : Window(nullptr, {0, 0, LCD_W, LCD_H})
{
  setWindowFlag(OPAQUE);

  etx_solid_bg(lvobj);

#if LV_USE_BIDI
  // LVGL's default base direction is LTR, which splits right-to-left text
  // into one run per word and shows the words in reverse order. With AUTO,
  // each text object takes its direction from its first strong character
  // (Arabic/Hebrew RTL, everything else LTR). base_dir is inherited, and
  // AUTO doesn't mirror flex/grid layouts (only RTL does).
  // text_align LEFT keeps unaligned text where it is today; with AUTO, LVGL
  // would right-align RTL text.
  lv_obj_t* roots[] = {lvobj, lv_layer_top(), lv_layer_sys()};
  for (auto root : roots) {
    lv_obj_set_style_base_dir(root, LV_BASE_DIR_AUTO, LV_PART_MAIN);
    lv_obj_set_style_text_align(root, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
  }
#endif
}

void MainWindow::emptyTrash()
{
  for (auto window : trash) {
    delete window;
  }
  trash.clear();
}

void MainWindow::run(bool trash)
{
  LvglWrapper::instance()->run();

#if defined(DEBUG_WINDOWS)
  auto start = time_get_ms();
#endif

  if (widgetRefreshEnable)
#ifdef LIVE_RENDER_PROBE
    RP_BLOCK(39,ViewMain::refreshWidgets());
#else
    ViewMain::refreshWidgets();
#endif

  auto opaque = Window::firstOpaque();
  if (opaque) {
#ifdef LIVE_RENDER_PROBE
    RP_BLOCK(41,opaque->checkEvents());
#else
    opaque->checkEvents();
#endif
  }

  auto copy = children;
  for (auto child : copy) {
    if (!child->deleted() && child->isBubblePopup()) {
      child->checkEvents();
    }
  }

  if (trash)
    emptyTrash();

#if defined(DEBUG_WINDOWS)
  auto delta = time_get_ms() - start;
  if (delta > 10) {
    TRACE_WINDOWS("MainWindow::run took %dms", delta);
  }
#endif
}

void MainWindow::shutdown()
{
  // Called when USB is connected in SD card mode

  // Delete main view screens
  LayoutFactory::deleteCustomScreens();

  // clear layer stack first
  for (Window* w = Window::topWindow(); w; w = Window::topWindow())
    w->closeWindow();

  clear();
  emptyTrash();

  panelWallpaper(nullptr);
  backgroundBitmap = nullptr;
}

// LVGL 8.4 uses the cover-event payload itself as an area in lv_img.c.
// For our untransformed RGB565 wallpaper the canvas covers its entire bounds.
// Let LVGL start there instead of first painting the window underneath.
static void wallpaperCover(lv_event_t* e)
{
#ifdef LIVE_RENDER_PROBE
  if (!rp_overdraw(1)) return;
#endif
  auto obj = lv_event_get_target(e);
  auto info = static_cast<lv_cover_check_info_t*>(lv_event_get_param(e));
  if (info->res == LV_COVER_RES_MASKED || !info->area ||
      lv_img_get_angle(obj) || lv_img_get_zoom(obj) != LV_IMG_ZOOM_NONE ||
      lv_obj_get_style_opa(obj, LV_PART_MAIN) != LV_OPA_COVER ||
      lv_obj_get_style_img_opa(obj, LV_PART_MAIN) != LV_OPA_COVER)
    return;

  lv_area_t bounds;
  lv_obj_get_content_coords(obj, &bounds);
  if (_lv_area_is_in(info->area, &bounds, 0))
    info->res = LV_COVER_RES_COVER;
}

bool MainWindow::setBackgroundImage(std::string& fileName)
{
  if (fileName.empty()) return false;

  // ensure you delete old bitmap
  if (backgroundBitmap != nullptr) {
    panelWallpaper(nullptr);
    backgroundBitmap->removeCanvas();
    delete backgroundBitmap;
  }

  // Try to load bitmap.
  backgroundBitmap = BitmapBuffer::loadBitmap(fileName.c_str(), BMP_RGB565);

  if (backgroundBitmap) {
    auto canvas = backgroundBitmap->addCanvas(this);
#ifdef ETX_PANEL_96
    const auto image = lv_canvas_get_img(canvas);
    panelWallpaper(image && image->header.w == LCD_W && image->header.h == LCD_H &&
                   image->header.cf == LV_COLOR_FORMAT_RGB565 && image->header.stride == LCD_W * 2
                       ? image->data : nullptr);
#else
    panelWallpaper(lv_canvas_get_img(canvas)->data);
#endif
    lv_obj_move_background(canvas);
    lv_obj_add_event_cb(canvas, wallpaperCover, LV_EVENT_COVER_CHECK, nullptr);
    return true;
  }

  return false;
}

// Note: windows closed while blocked are not destroyed until control returns
// to the top-level loop. Callers poll the closed window (e.g. dialog->deleted())
// and outer stack frames may still reference it.
void MainWindow::blockUntilClose(bool checkPwr, std::function<bool(void)> closeCondition, bool isError)
{
  // reset input devices to avoid
  // RELEASED/CLICKED to be called in a loop
  lv_indev_reset(nullptr, nullptr);

  if (isError) {
    // refresh screen and turn backlight on
    backlightEnable(BACKLIGHT_LEVEL_MAX);
    // On startup error wait for power button to be released
    while (pwrPressed()) {
      WDG_RESET();
      run(false);
      sleep_ms(10);
    }
  }

  while (!closeCondition()) {
    if (checkPwr) {
      auto check = pwrCheck();
      if (check == e_power_off) {
        boardOff();
#if defined(SIMU)
        return;
#endif
      } else if (check == e_power_press) {
        WDG_RESET();
        sleep_ms(1);
        continue;
      }
    }

    resetBacklightTimeout();
    if (isError)
      backlightEnable(BACKLIGHT_LEVEL_MAX);
    else
      checkBacklight();

    WDG_RESET();

    run(false);

    // state functions only (touch / key lock, backlight, volume)
    evalUISpecialFunctions(false);

    sleep_ms(10);
  }
}

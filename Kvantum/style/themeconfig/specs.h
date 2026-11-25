/*
 * Copyright (C) Pedram Pourang (aka Tsu Jan) 2014-2022 <tsujan2000@gmail.com>
 *
 * Kvantum is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Kvantum is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef SPEC_H
#define SPEC_H

#include <QStringList>
#include "drag/windowmanager.h"

namespace Kvantum {

/* Generic information about a theme */
typedef struct {
  QString author;
  QString comment;
  /* running on X11? (only used internally) */
  bool isX11;
  /* draggable from menubar, primary toolbar
     or anywhere possible (under X11 and Wayland)? */
  WindowManager::Drag x11drag;
  /* also, drag from buttons? */
  bool drag_from_buttons;
  /* should some settings of the current DE be respected? */
  bool respect_DE;
  /* show mnemonics only if Alt is pressed? */
  bool alt_mnemonic;
  /* click behavior for activating view items
     0 -> follow, 1-> single 2 -> double  */
  int click_behavior;
  /* align tabs with the left edge?
     (by default, they are centered) */
  bool left_tabs;
  /* always center tabs in the document mode? */
  bool center_doc_tabs;
  /* always center normal tabs? */
  bool center_normal_tabs;
  /* join inactive tabs together?
     (by default, they are joined) */
  bool joined_inactive_tabs;
  /* attach the active tab to the tab widget or
     the tabbar base? (by default, it is detached) */
  bool attach_active_tab;
  /* should tabs be half embedded in the tab widget
     (if it isn't in the document mode)? */
  bool embedded_tabs;
  /* when using tab separators, don't draw them for the active tab */
  bool no_active_tab_separator;
  /* number of pixels inactive tabs overlap the active one */
  int active_tab_overlap;
  /* mirror the top/left tab to draw the bottom/right tab also in
     the document mode? (By default, the bottom and right tabs are
     always the mirror images of the top and left tabs, respectively */
  bool mirror_doc_tabs;
  /* if tabs have frmae expansion, should only
     the frames of the active tab be expanded? */
  bool no_inactive_tab_expansion;
  /* extra margin between tab button(s) and tab frame */
  int tab_button_extra_margin;
  /* should the active tab text be bold */
  bool bold_active_tab;
  /* don't draw extra frames (some apps may have them)*/
  bool remove_extra_frames;
  /* raise and group neighbor toolbar buttons
     (which are the immediate children of their toolbar) */
  bool group_toolbar_buttons;
  /* the space between toolbar items */
  int toolbar_item_spacing;
  /* the space between toolbar items and toolbar frame */
  int toolbar_interior_spacing;
  /* the thickness of toolbar separators */
  int toolbar_separator_thickness;
  /* center toolbar handle
     instead of scaling it vertically? */
  bool center_toolbar_handle;
  /* 16-px icons for toolbars by default? */
  bool slim_toolbars;
  /* merge the background of menubar with
     that of toolbar when they're adjacent? */
  bool merge_menubar_with_toolbar;
  /* 0 -> follow, 1-> icon only 2 -> text only,
     3 -> text beside icon, 4 -> text under icon */
  int toolbutton_style;
  /* let progress indicator spread across the whole
     progress groove and not just its interior */
  bool spread_progressbar;
  /* thin progressbars? */
  int progressbar_thickness;
  /* spread a header so that its interior meets its view frame if possible? */
  bool spread_header;
  /* enable mouse tracking in menubars? */
  bool menubar_mouse_tracking;
  /* is compositing available (used internally) */
  bool hasCompositor;
  /* use composite effects
     (for now, only translucent menus
     or tooltips and their shadows) */
  bool composite;
  /* do we have translucent windows and dialogs? */
  bool translucent_windows;
  /* reduce window opacity by this percentage
     (if window translucency is enabled)?
     A negative value means reducing only the opacity of inactive windows. */
  int reduce_window_opacity;
  /* the same as above but for menus */
  int reduce_menu_opacity;
  /* list of apps that shouldn't have window translucency */
  QStringList opaque;
  /* blur what is behind translucent windows if possible? */
  bool blurring;
  /* blur what is behind menus/tooltips if possible? */
  bool popup_blurring;
  /* values needed for the KDE contrast effect: */
  qreal contrast, intensity, saturation;
  /* should buttons and comboboxes be animated
     under the cursor when their state changes? */
  bool animate_states;
  /* disable inactiveness */
  bool no_inactiveness;
  /* disable window/dialog patterns */
  bool no_window_pattern;
  /* depth of menu shadows */
  int menu_shadow_depth;
  /* blur radius of rendered menu shadows;
     with a positive value, the shadow isn't drawn with the SVG elements
     "menu-shadow-*" anymore but is really rendered by blurring the shape
     of the menu, so that the menu frame can be drawn with "menu-normal" */
  int menu_shadow_radius;
  /* offsets of rendered menu shadows */
  int menu_shadow_x_offset, menu_shadow_y_offset;
  /* color of rendered menu shadows */
  QString menu_shadow_color;
  /* whether the compositor draws the rendered menu shadow outside the menu,
     instead of the menu drawing it into a margin that it reserves for it
     (Wayland, with KDE Frameworks) */
  bool menu_shadow_compositor;
  /* with "menu_shadow_compositor", the space a menu keeps from the screen
     edges where the compositor pushes it against them: it is reserved inside
     the menu, as the whole shadow is otherwise, and nothing is drawn in it */
  int menu_edge_clearance;
  /* widths and colors of the two menu outlines, which are drawn by the code
     (without any SVG element) around the shape of the menu, the inner one
     coming right after the outer one. The widths may be fractional: they are
     rounded to whole device pixels, the opacity being reduced accordingly, so
     that hairlines are possible with a scale factor greater than 1. */
  qreal menu_outline_width, menu_inner_outline_width;
  QString menu_outline_color, menu_inner_outline_color;
  /* the corner radius of the menu, as its SVG element draws it; it is the
     default for the menu insets and for the blur radius */
  qreal menu_radius;
  /* The shape of the corners of the menu, as the "Squircle character" of
     Surfboard's dock: the handle of a cubic corner as a share of its radius.
     0.5523 (the default) is a circle; more makes the corner a squircle, which
     is drawn as the superellipse whose midpoint is that of the cubic corner,
     because that is how the blur effect masks a menu ("MenuSquircle" in
     Better Blur DX, with the exponent the same k gives). */
  qreal menu_squircle_k;
  /* the space before the first menu item and after the last one; a theme that
     names it gets exactly it, the vertical frame width included, while a
     negative value means the corner radius, if that is greater than the frame
     width, and the frame width otherwise */
  int menu_top_inset, menu_bottom_inset;
  /* colors of a manually drawn menu-item highlight and menu separator; when
     they are absent, the SVG elements are used, as before */
  QString menu_highlight_color, menu_separator_color;
  /* a plain background for the menu, drawn instead of its SVG element, whose
     corners can't follow "menu_radius" */
  QString menu_background_color;
  /* the exact color of the text and the shortcut hint of a highlighted entry;
     when it is absent, they keep the colors they have in every other state */
  QString menu_highlight_text_color;
  /* the corner radius and the margins of a manually drawn highlight; the
     margins may be fractional because they are drawn on whole device pixels
     and because the vertical one is the gap between two highlights, which
     should be able to follow a fractional item padding */
  qreal menu_highlight_radius;
  qreal menu_highlight_hmargin, menu_highlight_vmargin;
  /* whether the corners of the highlight are concentric with those of the
     menu -- their radius being the menu's minus the space between the two,
     with the shape of "menu_squircle_k" -- instead of "menu_highlight_radius" */
  bool menu_highlight_concentric;
  /* the space above and below the contents of a menu item, which replaces the
     vertical spacing of the "MenuItem" group; a negative value means that the
     theme decides, as before. It may be fractional: the height of an item is a
     whole number of pixels, so that only twice the padding has to land on one,
     which halves the step by which the height can be changed. */
  qreal menu_item_vpadding;
  /* should the shortcut hint of a menu item be drawn with the symbols that
     macOS shows in its menus (U+21E7 U+2318 and the key, for example) instead
     of the key names ("Ctrl+Shift+S")? Only the signs that are read at a glance
     are used; the keys whose sign is obscure (Del, Space, Home, Page Up, …) are
     given a short lowercase name instead ("del", "space", "home", "pg up"). */
  bool menu_shortcut_symbols;
  /* the color of the shortcut hint of a menu item; when it is absent, the
     disabled text color is used, as before. A disabled item is left out, as
     with "disabled.text.color". */
  QString menu_shortcut_color;
  /* the gap between the symbols of a shortcut hint, in pixels, so that they
     aren't crowded together; it is only used with "menu_shortcut_symbols",
     never splits a key name like "F12", and is made of space characters, so
     that it is rounded to a whole number of them */
  qreal menu_shortcut_spacing;
  /* Should the hint texts of a menu -- the shortcuts, the entries that are
     disabled and the separators -- be drawn as macOS draws them over a frosted
     surface? Such a text is painted into a premultiplied layer whose color
     channels are pushed past its alpha and then added to what is under it, so
     that it brightens the surface and lets its tint through the letters,
     instead of turning grey as plain translucency does. Nothing of the surface
     is read for that, so it works over a blur that only the compositor knows.
     The three numbers are those of QtQuick's MultiEffect, so that a value found
     there can be copied here: the alpha at which the glyphs are laid down, and
     the brightness and contrast that push their channels afterwards. */
  bool menu_vibrancy;
  int menu_vibrancy_alpha;
  qreal menu_vibrancy_brightness, menu_vibrancy_contrast;
  /* the thickness of a manually drawn menu separator, in pixels; zero means a
     single device pixel, as before */
  qreal menu_separator_thickness;
  /* The heading of a menu section -- what QMenu::addSection() names, which is a
     separator that carries a text and whose text was dropped until now. It is
     drawn in the color and the vibrancy of a hint, so that it reads as
     structure and not as an entry that can be picked, and these give it the
     size and the weight that set it apart from the entries under it. */
  qreal menu_section_font_scale;      // of the menu font
  bool menu_section_bold;
  qreal menu_section_letter_spacing;  // in pixels, added between the letters
  int menu_section_vpadding;          // above and under the heading
  /* The opacity of a disabled menu entry, between 0 and 1; a negative value
     means that the theme decides, as before. When it is set, a disabled entry
     and its shortcut are drawn in the color of a shortcut hint
     ("menu_shortcut_color", or the disabled text color) at this opacity, and in
     nothing else. Without it a menu shows four brightnesses -- a label, a hint,
     a disabled label at 40% of the *label* color, and a disabled hint -- where
     only two are meant: what is a label, and what is a hint. */
  qreal menu_disabled_opacity;
  /* the maximum height of a menu, as a percentage of the available height of
     its screen; beyond it, the menu is scrollable (if "scrollable_menu" is
     true). Zero means the whole screen, as before. */
  int menu_max_height;
  /* The glass outline of a menu ("menu_outline_style=glass"), as Surfboard's
     dock draws its Grid panel: light added to the menu surface along its
     border -- a crisp rim and a soft glow under it -- over a dark ring, in
     place of the inner outline. The light is added to the color channels of
     the surface without changing its alpha, so that it brightens whatever the
     compositor blurs behind the menu instead of covering it.
       - the glow and the rim: how far inwards they reach (in pixels) and how
         bright they are at the border (0..1), the glow falling off with an
         exponent of "falloff" while the rim falls off linearly;
       - the side rim: its strength beside the corners and at mid-height, as a
         share of the rim at the top and bottom, and the curve between the two
         (1 is linear, more fades it sooner);
       - bell ends: the light along the top and bottom swells towards the
         middle of the edge, and this is its share at the ends;
       - the dark ring is the outer outline ("menu_outline_width/color"), which
         is fainter along the top and bottom (the center strength) than at the
         sides, with a transition of "corner reach" times the corner radius;
       - the color of the light. */
  bool menu_glass;
  qreal menu_glass_glow_depth, menu_glass_glow_light, menu_glass_glow_falloff;
  qreal menu_glass_rim_depth, menu_glass_rim_light;
  qreal menu_glass_side_rim, menu_glass_side_rim_middle, menu_glass_side_rim_curve;
  qreal menu_glass_bell_ends;
  qreal menu_glass_outer_center_strength, menu_glass_outer_corner_reach;
  QString menu_glass_color;
  int menu_separator_height;
  /* the corner radius for blurring menus */
  int menu_blur_radius;
  /* should menuitems spread across the whole menu horizontally? */
  bool spread_menuitems;
  /* overlap between a submenu and its parent */
  int submenu_overlap;
  /* milliseconds to wait before opening a submenu
     (-1 means no popup, 0 means immediately) */
  int submenu_delay;
  /* depth of tooltip shadows */
  int tooltip_shadow_depth;
  /* the corner radius for blurring tooltips */
  int tooltip_blur_radius;
  /* no menu or tooltip shadow with compositing? */
  bool shadowless_popup;
  /* splitter width */
  int splitter_width;
  /* scrollbar width */
  int scroll_width;
  /* minimum scrollbar extent */
  int scroll_min_extent;
  /* should the scrollbar indicator (grip) be centered? */
  bool center_scrollbar_indicator;
  /* draw scroll arrows? */
  bool scroll_arrows;
  /* draw tree branch lines? */
  bool tree_branch_line;

  /* slider width */
  int slider_width;
  /* width and height of slider handle */
  int slider_handle_width;
  int slider_handle_length;
  int tickless_slider_handle_size;

  /* width and height of checkbox
     and radio button indicators */
  int check_size;
  /* delay before showing tooltip (in milliseconds)*/
  int tooltip_delay;
  /* draw spin indicators vertically
     and inside the spin line-edit? */
  bool vertical_spin_indicators;
  /* draw spin indicators horizontally
     but inside the spin line-edit? */
  bool inline_spin_indicators;
  /* draw the spin separator for inline spin indicators too? */
  bool inline_spin_separator;
  /* width of a horizontal spin button */
  int spin_button_width;
  /* draw an editable combobox as a lineedit with arrow? */
  bool combo_as_lineedit;
  /* should the combo arrow button be square? */
  bool square_combo_button;
  /* use popup menu for combo popup */
  bool combo_menu;
  /* when using menu for combo popup, should checkboxes be hidden? */
  bool hide_combo_checkboxes;
  /* should combo boxes have focus rect?
     (usually they don't need it) */
  bool combo_focus_rect;
  /* should popup menus support scrolling? */
  bool scrollable_menu;
  /* how far the items of a scrolled menu fade out towards its scroll arrows,
     instead of being cut where the arrows begin; zero for the cut */
  int menu_scroll_fade;
  /* fill rubber band rectangle with highlight color? */
  bool fill_rubberband;
  /* put the groupbox label above the frame?
     (it's on the frame by default) */
  bool groupbox_top_label;
  /* shift the contents of a pushbutton when it's down?
     (the contennts are shifted by default) */
  //bool button_contents_shift;
  /* draw scrollbars within view */
  bool scrollbar_in_view;
  /* show scrollbars only when needed? */
  bool transient_scrollbar;
  /* should transient scrollbars have
     translucent grooves behind them when needed? */
  bool transient_groove;
  /* the layout of dialog buttons */
  int dialog_button_layout;

  int layout_spacing;
  int layout_margin;

  int small_icon_size;
  int large_icon_size;
  int button_icon_size;
  int toolbar_icon_size;
} theme_spec;

/* General colors */
typedef struct {
  QString windowColor;
  QString inactiveWindowColor;
  QString baseColor;
  QString inactiveBaseColor;
  QString altBaseColor;
  QString inactiveAltBaseColor;
  QString buttonColor;
  QString lightColor;
  QString midLightColor;
  QString darkColor;
  QString midColor;
  QString shadowColor;
  QString highlightColor;
  QString inactiveHighlightColor;
  QString tooltipBaseColor;
  QString textColor;
  QString inactiveTextColor;
  QString windowTextColor;
  QString inactiveWindowTextColor;
  QString buttonTextColor;
  QString disabledTextColor;
  QString tooltipTextColor;
  QString highlightTextColor;
  QString inactiveHighlightTextColor;
  QString linkColor;
  QString linkVisitedColor;
  QString progressIndicatorTextColor;
  QString progressInactiveIndicatorTextColor;
} color_spec;

/* Hacks */
typedef struct {
  /* don't draw any background or frame for Dolphin's
     view (nice when the window bg has a gradient) */
  bool transparent_dolphin_view;
  /* don't draw any background for PCManFM-qt's side pane */
  bool transparent_pcmanfm_sidepane;
  /* don't draw any background or frame for PCManFM-qt's view */
  bool transparent_pcmanfm_view;
  /* separate icon size for LXQT's main menus? */
  int lxqtmainmenu_iconsize;
  /* blur the region behind a window background that is
     explicitly made translucent by its app? */
  bool blur_translucent;
  /* transparent background for the label of KTitleWidget
     (nice when the window bg has a gradient) */
  bool transparent_ktitle_label;
  /* transparent background for (KDE) menu titles */
  bool transparent_menutitle;
  /* Some apps don't respect dark themes.
     Fix that as far as possible! */
  bool respect_darkness;
  /* show size grips as far as possible? */
  bool forceSizeGrip;
  /* tint icons with the highlight color
     on mouseover by this percentage */
  int tint_on_mouseover;
  /* don't tint icons with the highlight color on selecting them */
  bool no_selection_tint;
  /* set the opacity of disabled icons by this percentage */
  int disabled_icon_opacity;
  /* don't use bold font for default pushbuttons? */
  bool normal_default_pushbutton;
  /* no icon for pushbuttons as far as possible? */
  bool iconless_pushbutton;
  /* should tool buttons be transparent
     when they contain only an arrow? */
  bool transparent_arrow_button;
  /* no icon for menuitems? */
  bool iconless_menu;
  /* only style the top toolbar? */
  bool single_top_toolbar;
  /* style vertical toolbars? */
  bool style_vertical_toolbars;
  /* should the scroll jump be done by middle clicking?
     (By default, it's done by left clicking.) */
  bool middle_click_scroll;
  /* should forms be drawn centered? */
  bool centered_forms;
  /* enable kinetic scrolling? */
  bool kinetic_scrolling;
  /* enable window translucency and gradient with
     non-integer scale factors? (disabled because of Qt's bugs) */
  bool noninteger_translucency;
  /* no blurring for inactive windows? */
  bool blur_only_active_window;
} hacks_spec;

/* Generic information about a frame */
typedef struct {
  /* Element name */
  QString element;
  /* Element name for frame expansion */
  QString expandedElement;
  /* custom element name of the focus rectangle */
  QString focusRectElement;
  /* has a frame? */
  bool hasFrame;
  /* has a focus frame? */
  bool hasFocusFrame;
  /* frame size */
  int top,bottom,left,right;
  /* expanded frame size */
  int topExpanded,bottomExpanded,leftExpanded,rightExpanded;
  /* should be attached to its adjacent widget? (used internally) */
  bool isAttached;
  /* position with horizontal and/or vertical attachement (used internally):
     0 -> middle (totally attached),
     -1 -> left/top, (attached to right/bottom)
     1 -> right/bottom, (attached to left/top)
     2 -> left+right/top+bottom (not attached horizontally/vertically) */
  int HPos,VPos;
  /* pattern size */
  int ps;
  /* if a widget's smallest dimension isn't greater than this,
     its frames (corners) will be expanded as far as possible */
  int expansion;
} frame_spec;

/* Generic information about a frame interior */
typedef struct {
  /* Element name */
  QString element;
  /* has an interior? */
  bool hasInterior;
  /* has a focus interior? */
  bool hasFocusInterior;
  /* Pattern sizes. They're always nonnegative but, only internally,
     a negative px means no tiling pattern regardless of actual values
     and px=-2 means that, in addition, windows (dialogs) are translucent. */
  int px,py;
} interior_spec;

/* Generic information about widget indicators */
typedef struct {
  /* Element name */
  QString element;
  /* size */
  int size;
} indicator_spec;

/* Generic information about the size of a widget */
typedef struct {
  /* min width or height of some widgets */
  int minH;
  int minW;
  /* should the values be added to the current width/height?
     (only used internally) */
  bool incrementW, incrementH;
} size_spec;

/* Generic information about text and icons (labels) */
typedef struct {
  /* normal text color */
  QString normalColor;
  QString normalInactiveColor;
  /* focused text color */
  QString focusColor;
  QString focusInactiveColor;
  /* pressed text color */
  QString pressColor;
  QString pressInactiveColor;
  /* toggled text color */
  QString toggleColor;
  QString toggleInactiveColor;
  /* use bold font? */
  bool boldFont;
  /* the weight of the bold font (if any) */
  QFont::Weight boldness;
  /* use italic font? */
  bool italicFont;
  /* has shadow */
  bool hasShadow;
  /* shadow shift */
  int xshift,yshift;
  /* shadow color */
  QString shadowColor;
  QString inactiveShadowColor;
  /* shadow alpha */
  int a;
  /* shadow depth */
  int depth;
  /* has margins ? */
  bool hasMargin;
  /* text margins */
  int top,bottom,left,right;
  /* text-icon spacing */
  int tispace;
} label_spec;

/* Fill the specs with their default values */

static inline void default_frame_spec(frame_spec &fspec) {
  fspec.hasFrame = false;
  fspec.hasFocusFrame = false;
  fspec.top = fspec.bottom = fspec.left = fspec.right = 0;
  fspec.topExpanded = fspec.bottomExpanded = fspec.leftExpanded = fspec.rightExpanded = 0;
  fspec.isAttached = false;
  fspec.HPos = fspec.VPos = 2; // not attached
  fspec.ps = 0;
  fspec.expansion = 0;
}

static inline void default_interior_spec(interior_spec &ispec) {
  ispec.hasInterior = true;
  ispec.hasFocusInterior = false;
  ispec.px = ispec.py = 0;
}

static inline void default_indicator_spec(indicator_spec &dspec) {
  dspec.size = 15;
}

static inline void default_label_spec(label_spec &lspec) {
  lspec.boldFont = false;
  lspec.boldness = QFont::Bold;
  lspec.italicFont = false;
  lspec.hasShadow = false;
  lspec.xshift = 0;
  lspec.yshift = 1;
  lspec.shadowColor = QString("#000000");
  lspec.a = 255;
  lspec.depth = 1;
  lspec.hasMargin = false;
  lspec.top = lspec.bottom = lspec.left = lspec.right = 0;
  lspec.tispace = 0;
}

static inline void default_size_spec(size_spec &sspec) {
  sspec.minH = sspec.minW = 0;
  sspec.incrementW = sspec.incrementH = false;
}

static inline void default_theme_spec(theme_spec &tspec) {
  tspec.isX11 = false;
  tspec.x11drag = WindowManager::DRAG_ALL;
  tspec.drag_from_buttons = false;
  tspec.respect_DE = true;
  tspec.alt_mnemonic = true;
  tspec.click_behavior = 0;
  tspec.left_tabs = false;
  tspec.center_doc_tabs = false;
  tspec.center_normal_tabs = false;
  tspec.joined_inactive_tabs = true;
  tspec.attach_active_tab = false;
  tspec.embedded_tabs = false;
  tspec.no_active_tab_separator = false;
  tspec.active_tab_overlap = 0;
  tspec.mirror_doc_tabs = true;
  tspec.no_inactive_tab_expansion = false;
  tspec.tab_button_extra_margin = 0;
  tspec.bold_active_tab = false;
  tspec.remove_extra_frames = false;
  tspec.group_toolbar_buttons = false;
  tspec.toolbar_item_spacing = 0;
  tspec.toolbar_interior_spacing = 0;
  tspec.toolbar_separator_thickness = -1;
  tspec.center_toolbar_handle = false;
  tspec.slim_toolbars = false;
  tspec.merge_menubar_with_toolbar = false;
  tspec.toolbutton_style = 0;
  tspec.spread_progressbar = false;
  tspec.progressbar_thickness = 0;
  tspec.spread_header = false;
  tspec.menubar_mouse_tracking = true;
  tspec.hasCompositor = false;
  tspec.composite = false;
  tspec.translucent_windows = false;
  tspec.reduce_window_opacity = 0;
  tspec.reduce_menu_opacity = 0;
  tspec.opaque = QStringList() << "kscreenlocker" << "wine";
  tspec.blurring = false;
  tspec.popup_blurring = false;
  tspec.contrast = static_cast<qreal>(1);
  tspec.intensity = static_cast<qreal>(1);
  tspec.saturation = static_cast<qreal>(1);
  tspec.animate_states = false;
  tspec.no_inactiveness = false;
  tspec.no_window_pattern = false;
  tspec.menu_shadow_depth = 0;
  tspec.menu_shadow_radius = 0;
  tspec.menu_shadow_x_offset = 0;
  tspec.menu_shadow_y_offset = 0;
  tspec.menu_shadow_color = QString("#00000080");
  tspec.menu_shadow_compositor = false;
  tspec.menu_edge_clearance = 4;
  tspec.menu_outline_width = static_cast<qreal>(0);
  tspec.menu_inner_outline_width = static_cast<qreal>(0);
  tspec.menu_outline_color = QString("#00000060");
  tspec.menu_inner_outline_color = QString("#ffffff28");
  tspec.menu_radius = static_cast<qreal>(0);
  tspec.menu_squircle_k = static_cast<qreal>(0.5522847498);
  tspec.menu_top_inset = -1;
  tspec.menu_bottom_inset = -1;
  tspec.menu_highlight_text_color = QString();
  tspec.menu_highlight_radius = static_cast<qreal>(0);
  tspec.menu_highlight_concentric = false;
  tspec.menu_highlight_hmargin = static_cast<qreal>(0);
  tspec.menu_highlight_vmargin = static_cast<qreal>(0);
  tspec.menu_item_vpadding = static_cast<qreal>(-1);
  tspec.menu_shortcut_symbols = false;
  tspec.menu_shortcut_color = QString();
  tspec.menu_shortcut_spacing = static_cast<qreal>(0);
  tspec.menu_vibrancy = false;
  tspec.menu_vibrancy_alpha = 8;
  tspec.menu_vibrancy_brightness = static_cast<qreal>(8.8);
  tspec.menu_vibrancy_contrast = static_cast<qreal>(7);
  tspec.menu_separator_thickness = static_cast<qreal>(0);
  tspec.menu_section_font_scale = static_cast<qreal>(0.9);
  tspec.menu_section_bold = true;
  tspec.menu_section_letter_spacing = static_cast<qreal>(0.3);
  tspec.menu_section_vpadding = 4;
  tspec.menu_disabled_opacity = static_cast<qreal>(-1);
  tspec.menu_max_height = 0;
  /* the glass of the dock's Grid panel, with a side rim that stays faintly
     visible at mid-height, as it does on a macOS menu */
  tspec.menu_glass = false;
  tspec.menu_glass_glow_depth = static_cast<qreal>(30.7);
  tspec.menu_glass_glow_light = static_cast<qreal>(0.04);
  tspec.menu_glass_glow_falloff = static_cast<qreal>(2.5);
  tspec.menu_glass_rim_depth = static_cast<qreal>(1);
  tspec.menu_glass_rim_light = static_cast<qreal>(0.328);
  tspec.menu_glass_side_rim = static_cast<qreal>(0.35);
  tspec.menu_glass_side_rim_middle = static_cast<qreal>(0.15);
  tspec.menu_glass_side_rim_curve = static_cast<qreal>(1);
  tspec.menu_glass_bell_ends = static_cast<qreal>(0.7);
  tspec.menu_glass_outer_center_strength = static_cast<qreal>(0.45);
  tspec.menu_glass_outer_corner_reach = static_cast<qreal>(0.3);
  tspec.menu_glass_color = QString("#ffffff");
  tspec.menu_separator_height = 10;
  tspec.menu_blur_radius = 0;
  tspec.spread_menuitems = false;
  tspec.submenu_overlap = 0;
  tspec.submenu_delay = 250;
  tspec.tooltip_shadow_depth = 0;
  tspec.tooltip_blur_radius = 0;
  tspec.shadowless_popup = false;
  tspec.splitter_width = 7;
  tspec.scroll_width = 12;
  tspec.scroll_min_extent = 36;
  tspec.center_scrollbar_indicator = false;
  tspec.scroll_arrows=true;
  tspec.tree_branch_line=false;
  tspec.slider_width = 8;
  tspec.slider_handle_width = 16;
  tspec.slider_handle_length = 16;
  tspec.tickless_slider_handle_size = 0;
  tspec.check_size = 13;
  tspec.tooltip_delay = -1;
  tspec.vertical_spin_indicators = false;
  tspec.inline_spin_indicators = false;
  tspec.inline_spin_separator = false;
  tspec.spin_button_width = 16;
  tspec.combo_as_lineedit = false;
  tspec.square_combo_button = false;
  tspec.combo_menu = false;
  tspec.hide_combo_checkboxes = false;
  tspec.combo_focus_rect = false;
  tspec.scrollable_menu = true;
  tspec.menu_scroll_fade = 0;
  tspec.fill_rubberband = false;
  tspec.groupbox_top_label = false;
  //tspec.button_contents_shift = true;
  tspec.scrollbar_in_view = false;
  tspec.transient_scrollbar = false;
  tspec.transient_groove = false;
  tspec.dialog_button_layout = 0;
  tspec.layout_spacing = 3;
  tspec.layout_margin = 6;
  tspec.small_icon_size = 16;
  tspec.large_icon_size = 32;
  tspec.button_icon_size = 16;
  tspec.toolbar_icon_size = 22;
}

static inline void default_color_spec(color_spec &cspec) {
  cspec.shadowColor = QString("#000000");
}

static inline void default_hacks_spec(hacks_spec &hspec) {
  hspec.transparent_dolphin_view = false;
  hspec.transparent_pcmanfm_sidepane = false;
  hspec.transparent_pcmanfm_view = false;
  hspec.lxqtmainmenu_iconsize = 0;
  hspec.blur_translucent = false;
  hspec.transparent_ktitle_label = false;
  hspec.transparent_menutitle = false;
  hspec.respect_darkness = false;
  hspec.forceSizeGrip = false;
  hspec.tint_on_mouseover = 0;
  hspec.no_selection_tint = false;
  hspec.disabled_icon_opacity = 100;
  hspec.normal_default_pushbutton = false;
  hspec.iconless_pushbutton = false;
  hspec.transparent_arrow_button=false;
  hspec.iconless_menu = false;
  hspec.single_top_toolbar = false;
  hspec.style_vertical_toolbars = false;
  hspec.middle_click_scroll = false;
  hspec.centered_forms = false;
  hspec.kinetic_scrolling = false;
  hspec.noninteger_translucency = false;
  hspec.blur_only_active_window = false;
}

}

#endif

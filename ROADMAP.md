# Roadmap — menu rendering polish

Follow-up work on the `menu-rendered-shadows` branch, after the rendered shadows,
native outlines, manual highlights, corner radius and insets landed. Everything
here is a finishing touch; the rendering itself is stable.

Active theme while this was written: **Rancho** (`~/.config/Kvantum/Rancho/Rancho.kvconfig`),
with `menu_radius=8`, `menu_shadow_depth=10`, `iconless_menu=true`.

---

## 1. Anti-aliased menu blur corners — code done, **not yet deployed**

The blurred backdrop behind a menu had hard, stair-stepped corners while the menu
itself was drawn antialiased.

**Cause.** `BlurHelper::blurRegion()` rounds the menu's blur region itself, by
uniting four `QRegion::Ellipse` corners — a region is quantized to whole pixels,
so those corners can only ever be aliased. The compositor then did nothing to
help: in better-blur-dx a menu satisfies `Window::hasTrustedBlurRegion()`
(it requests blur, has no decoration and no caption), so `getEffectiveBorderRadius()`
returns the window's own — null — radius, `shapeMask` stays 0 and the blur is
composited through `drawCached()` with **no shader mask at all**. The region was
the only thing shaping the corner.

**Fix.** Let the compositor own the menu corner and mask it with the effect's
existing coverage-based AA, the way the dock plate and its pointed tooltips
already are.

Why not the other routes:
- `WindowOverrides` can't reach menus — `overrideMatchesWindow()` only matches
  `resourceClass`/`resourceName`, and a menu carries its application's class, so
  an entry would hit the app's main window too. Dock and tooltip use hardcoded
  window detection for the same reason.
- The radius can't be handed over from the client. There's no Wayland protocol
  for it, and `window()->borderRadius()` is only ever set by decorations. So it
  is configured, and deriving it from the region instead was rejected: the region
  is integer-quantized *and* carries Kvantum's deliberate `radius + 1` safety
  margin, which would show as ~1px of blur lead at every corner.

### Changes in `~/Desktop/kwin-effects-better-blur-dx-2.2.0` (branch `feat/settings-ui-latest`)

| File | Change |
|---|---|
| `src/blur.kcfg` | new `MenuRadius` (Double, 0.0) and `MenuSquircle` (Bool, false) |
| `src/window_manager.hpp` | `m_menuRadius`, `m_menuSquircle`; `usesMenuMask()`, `menuRadius()`, `menuSquircle()` |
| `src/window_manager.cpp` | reads both keys in `reconfigure`; `usesMenuMask()` reuses `Window::isMenu()` (plus `isComboBox()`), gated on `MenuRadius > 0` |
| `src/blur.cpp` | in `blur()`: new `menuMask` flag feeding `shapeMask`; inside `drawFinalCached` the mask box comes from `blurRegion(w).boundingRect()` for menus, and the radius is **not** rounded to whole device pixels |

**A Wayland menu has no window type.** It's an `xdg_popup`, so `isPopupMenu()`,
`isDropdownMenu()` and `isComboBox()` are all false and only `isPopupWindow()`
answers for it. That's exactly why `BBDX::Window::isMenu()` (`src/window.cpp:740`)
ORs the four together, and `usesMenuMask()` reuses it through `findWindow()`
rather than testing window types itself. A first attempt that matched only the
three X11 types detected nothing on Wayland: no mask was applied, and since the
style had already stopped rounding the region, menus came out with *square* blur
corners. If menu detection ever looks wrong again, this is the first thing to
check.

Two further details worth keeping:
- The mask box is the **blur region**, not `frameGeometry()`. A menu reserves the
  room for its shadow inside its own surface, so the frame is larger than the
  menu one sees; the blur region already excludes that margin, so this needs no
  extra inset config (unlike `PlateMaskInset`).
- `MenuRadius` is scaled by the viewport but deliberately not `.rounded()`. It is
  the exact radius the style painted with, and the mask is antialiased anyway, so
  rounding would only misplace the corner at fractional scale factors.

`MenuSquircle` defaults to **false** on purpose: `cutMenuCorners()`
(`Kvantum/style/rendering.cpp:137`) uses `QPainterPath::addRoundedRect`, i.e.
circular corners. The squircle (superellipse, exponent 3.1) matches the dock, not
the menu — turning it on only makes sense if the menu geometry is switched to a
superellipse too, which would mean changing `cutMenuCorners` and thereby the
panel, outline and shadow tiles together.

### Remaining steps (not done — needs sudo and a live check)

```sh
cd ~/Desktop/kwin-effects-better-blur-dx-2.2.0/build && sudo cmake --install .
```

then both of:

1. `~/.config/Kvantum/Rancho/Rancho.kvconfig`, under `[General]`: `menu_blur_radius=0`
   — the style must stop rounding the region, or its quantized corners clip the
   mask and nothing changes.
2. `kwinrc`, `[Effect-better-blur-dx]`: `MenuRadius=8` (must equal `menu_radius`).

Order between the two doesn't matter; only the end state does. Applying either
one alone leaves menus square-cornered in the meantime.

Reload the effect without logging out:

```sh
qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.unloadEffect better_blur_dx
qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.loadEffect   better_blur_dx
```

Not exposed in the effect's KCM — same as `SquircleExponent` and `PlateMaskInset`,
which are config-only by design.

---

## 2. Application icons in "Open With" submenus — done

With `iconless_menu=true` the app icons vanished from KIO's "Open With" /
"Open Folder With" submenus, where the icon is what tells the applications apart.
They are shown again there, while the "Open with…" entries of the menu that owns
the submenu stay iconless.

`Style::menuHasAppIcons()` (`Kvantum/style/Kvantum.cpp`, above `isWidgetInactive`)
answers it, and `CE_MenuItem` and `CT_MenuItem` both use a local `iconlessMenu`
instead of `hspec_.iconless_menu` — the size path matters as much as the paint
path, or the icon column wouldn't be reserved.

A menu counts as a submenu when its parent widget is a `QMenu` **or** its
triggering action belongs to one (`associatedObjects()` on Qt 6,
`associatedWidgets()` on Qt 5) — the second test covers menus attached with
`QAction::setMenu()`, where `menuAction()` is not the visible action. The result
is cached on the menu as `_kv_app_icons`.

**Known limit:** the title match is on the English `"Open With"` / `"Open Folder
With"` (accelerator `&` stripped, case-insensitive prefix). KIO has no
objectName, no public tag and no locale-independent marker on that submenu — the
only stable identity is `KService` data on the child actions, which the style
can't link against. Under a non-English locale the feature simply doesn't fire
and menus stay iconless, i.e. it degrades to the old behaviour. If that ever
matters, the cheapest fix is a theme key listing extra titles.

---

## 3. `QString::arg` journal spam — done

```
QString::arg: Argument missing: "kv_menu_outline-94218650663024-menu-menu-12-1-2-2415919104-553648127", 1.5
```

`menuShadowTiles()` chained 10 `.arg()` calls onto a format string with 9 place
markers, and `menuOutlineTiles()` 9 onto 8, so `pixelRatio` was dropped from both
cache keys and warned on every menu paint. Added the missing `%10` / `%9`
(`Kvantum/style/rendering.cpp` and `qt5/rendering5.cpp`).

`pixelRatio` does belong in those keys: `menuShapeMask()` uses it directly for
`cutMenuCorners`, so it is not fully captured by the already-encoded device-pixel
integers. `menuPanelPixmap()` was checked and is correct.

---

## 4. Shortcut hints use the disabled text colour — done

Shortcut hints (`Ctrl+F5`, `F2`, …) were the label colour at 80% alpha, which read
as too bright. They now take `disabled.text.color` from the theme in every state,
so hints, disabled entries and the hints of disabled entries share one colour
(`Kvantum/style/Kvantum.cpp` and `qt5/Kvantum5.cpp`, `CE_MenuItem`).

Disabled items (`state == 0`) are left on their existing path, and when the theme
sets no `disabled.text.color` the old 80%-alpha behaviour is kept as a fallback.

**Watch for:** on a highlighted item the background is the highlight colour, and
`disabled.text.color` (a mid grey in most themes) can be low-contrast there. If
that reads badly, give state 2 (focus) its own treatment.

Not ported to `qt4/Kvantum4.cpp`: its `CE_MenuItem` has a different structure, no
paler-shortcut logic to begin with, and the Qt4 build isn't configured here, so
the change couldn't be verified.

---

## 5. Combo popup nits — two done, one settled as not ours

**The popup kept an item highlighted after the cursor left it** — done. Qt makes
the item under the cursor the *current* one and leaves it selected; a menu
unhighlights instead. The selection is now cleared on `QEvent::Leave`, the
current index untouched.

Worth knowing: the combo popup was **never watched by the style**. `polish()`
only ever installed the event filter on `QMenu`, so every
`QComboBoxPrivateContainer` branch in `eventFilter()` was dead code — including
the Qt ≥ 6.11 Wayland constraint adjustment for combo menus, which had therefore
never been applied. Installing the filter revives those too.

**Scroll arrows on a 2-item popup with room to spare** — not a Kvantum bug,
don't chase it again. `combo_menu=true` makes `SH_ComboBox_Popup` true, which
puts Qt on the path where it places the popup relative to the screen and shows
its top/bottom arrows when it decides the list doesn't fit. Inside System
Settings' QML host, a widget KCM's combo reports a screen rect that makes Qt
clamp needlessly. Verified with a standalone probe using the same widgets as the
Better Blur DX KCM — bare, with the KCM's root stylesheet, and with its
`setFixedWidth`, at scale 1.0/1.25/1.5/2.0: every case gave a correct popup with
the arrows hidden and a scrollbar with no range. So neither the stylesheet nor
the fixed width is involved. Plain widget apps (Dolphin, KWrite, Kvantum Manager
and Preview) are all fine. `combo_menu=false` would dodge it at the cost of every
combo popup's appearance.

---

## 6. The dock's own menu — done

`~/dev/svelte-dock`'s right-click menu is a Qt + LayerShellQt *regular* window
(app_id `surfboard-menu`), not an `xdg_popup`, so no window type answers for it
and its blurred corners stayed square while its real-popup submenus were already
right. The effect matches it by resource class now, as it does the plate and the
tooltip. **Nothing in the dock had to change** — its class is already distinct
from `surfboard-plate`, Kvantum sets its blur region, and the mask is shaped
after that region, so the shadow margin reserved inside the surface is handled.

---

## 7. A pointing arrow for the dock's menu — tried and dropped

The dock's tooltips and its task thumbnail popup have a macOS-style arrow, and
the right-click menu was the last surface without one. It was built and it
worked: new `menu_arrow_height` / `menu_arrow_half_width` / `menu_arrow_shoulder`
/ `menu_arrow_tip_radius` keys, the arrow in the silhouette so the background,
both outlines and the rendered shadow all followed it, and full-size untiled
shadow and outline renderers, because a 9-slice middle stretches and an arrow
sits at one position on one edge. It was reverted on 2026-08-08 -- not because
it looked wrong, but because of what it cost to keep.

What made it not worth it, in order:

- **Scoping needed a duplicated theme.** Kvantum's `inherits` is section-level
  within one config; there is no theme-to-theme inheritance. Restricting the
  arrow to the dock through `[Applications]` therefore means a full copy of the
  theme that has to track every later edit of the original.
- **The geometry lives in two places.** The style paints the arrow and the
  effect masks the blur to it, from `PointedTooltip*` in `kwinrc` -- the same
  four numbers, kept equal by hand, in the same units, both scaled by the device
  pixel ratio.
- **A centred arrow looks fake, and there is no channel for a real one.** The
  menu is centred on the icon but clamped 4px from the screen edges, so the
  arrow drifts off the outermost icons. The style can paint it anywhere, but the
  effect needs the same x, and `WindowOverrides` is static config -- there is no
  per-window protocol for it.

**If it is ever picked up again, solve the channel first**, because everything
else was tractable. The promising route is for the effect to *derive* the arrow
centre from the blur region the style already publishes -- read it off the
region's bottom rows and feed the shader a new uniform (`tooltipStyle.z`/`.w`
are free) -- so nothing has to be sent and the two sides can't drift. Two other
things learned the hard way: gating per menu rather than per app means threading
the widget through `getMenuInset()`/`getExtraMenuInset()`, which take none
today; and the arrow's space belongs in those insets, not in `getMenuMargin()`,
which is a single number for both ends and would pad the top too.

---

## 8. macOS-style shortcut hints — done

Three `[General]` keys, all inert by default, in `CE_MenuItem` of
`Kvantum/style/Kvantum.cpp` and `qt5/Kvantum5.cpp`:

- **`menu_shortcut_symbols`** (bool, default `false`) — draws a hint with the
  symbols macOS uses, so `Ctrl+Shift+S` becomes `⇧⌘S`. `Ctrl` is mapped to the
  command sign and `Meta` to the control sign on purpose: the aim is to look
  like a Mac menu, not to name the X11 modifiers. The modifiers are always
  ordered `⌃⌥⇧⌘`, whatever order they were written in. A chord whose parts
  aren't all recognized is returned untouched, so an exotic key name is never
  mangled, and a sequence like `Ctrl+K, Ctrl+B` is translated chord by chord.
  The symbols are shorter than the key names, so they can replace them before
  anything is measured, and `CT_MenuItem` needs no change.

  **Not every key gets a sign.** Only the ones that are read at a glance are
  kept — the arrows, `↩` and `⌫`, which is the sign Android puts on its
  keyboards. The rest have signs nobody recognizes (`⌦` for Del, `␣` for Space,
  `↖` for Home, `⇞`/`⇟` for the page keys), so those keys are *named* instead,
  in a short lowercase spelling that sits beside the signs without shouting
  over them:

  | Qt says | hint | Qt says | hint |
  |---|---|---|---|
  | `Home`, `Home Page` | home | `Space` | space |
  | `End` | end | `Del` | del |
  | `PgUp` | pg up | `Ins` | ins |
  | `PgDown` | pg down | `Tab` | tab |
  | `Esc` | esc | | |

  `Home Page` is Qt's name for the browser key (`Qt::Key_HomePage`); `home`
  says the same thing without the verbosity. The older spellings Qt no longer
  emits (`Delete`, `Escape`, `PageUp`, …) are matched too, in case something
  else produces them.

  **The names are plain strings, and deliberately so.** Drawing them as small
  capitals was tried and dropped: `QFont::SmallCaps` is a property of the font,
  and the hint is one `drawText`, so it can't be aimed at the names alone — it
  reached every lowercase letter in the hint, including keys in neither table
  (`Media Play` came out as `Mᴇᴅɪᴀ Pʟᴀʏ`). Aiming it properly would mean
  drawing the sign prefix and the name as two runs with their own fonts and
  splitting the rect between them, which is a lot of paint-path machinery for
  a typographic nicety. If it's ever wanted, that's the way, or Unicode small
  capitals in the table itself (`ʜᴏᴍᴇ`) — but `ꜱ` (U+A731) and `ɢ` (U+0262)
  are missing from many UI fonts, so that needs an `inFont()` fallback.
- **`menu_shortcut_color`** (default empty) — an explicit hint colour that wins
  over the `disabled.text.color` behaviour of section 4. Disabled entries are
  left out of it (`state != 0`), so they keep the theme's disabled colour just
  as they do there.
- **`menu_shortcut_spacing`** (px, `0`–`16`, default `0`) — the gap between the
  symbols.

**The spacing dead end:** it was first done with
`QFont::setLetterSpacing(QFont::AbsoluteSpacing, …)` on the painter's font.
That spaces *every* character pair, so `F12` became `F 1 2` and `Home Page`
came apart; it also added a gap after the last character, which pushed a
right-aligned hint off the edge and needed the label rect widened to
compensate. The gap now lives in the string instead: `macShortcutChord()`
collects the symbols and the key into a `QStringList` and joins them with a
spacer, so it only ever lands *between* components and never inside a key name.
No trailing gap, so the rect adjustment is gone too.

**Consequences worth knowing:**

- The spacer is made of characters — thin spaces (U+2009) when the font has
  them, ordinary spaces otherwise — so the width is rounded to a whole number
  of them (~2px granularity with the default font), and any positive spacing
  gives at least one space.
- Because the gap is inserted by `macShortcutChord()`, spacing only does
  anything when `menu_shortcut_symbols` is on.
- A named key must not be wider than the Qt text it replaces, or the hint eats
  into the label, because the menu was measured from Qt's text. With a modifier
  there is always room to spare — the signs are far narrower than `Ctrl+Shift+`.
  Bare, with no modifier, three names are a hair wider: `pg up` 32.64px against
  `PgUp` 30.77px and `pg down` 49.08px against `PgDown` 47.22px (the space costs
  ~1.9px), and `end`/`esc` by under 0.1px, which is rounding. Dropping the space
  (`pgup`, `pgdn`) would remove even that.
- `CT_MenuItem` reserves a fixed `fontMetrics().height() * 3` for the hint,
  regardless of what it says. Symbols are shorter than key names so there is
  normally slack, but a large spacing on a four-modifier shortcut can still eat
  it. The old letter-spacing had the same unbudgeted growth, so this is not a
  regression — but if hints ever collide with labels, that reservation is the
  place to fix it.

Verified by extracting `macShortcutChord`/`macShortcutText`/`macShortcutSpacer`
verbatim into a standalone probe (a `sed` range, so the probe can't drift from
the source) and printing the codepoints for `F12`, `Home Page`, `Ctrl++`,
`Ctrl+,`, `Ctrl+K, Ctrl+B`, `Meta+Alt+Shift+Ctrl+A` and an unrecognized
`Hyper+X`, at several spacings. The key names to match were taken from
`QKeySequence::toString(NativeText)` rather than guessed — worth doing, because
the first table matched `pageup`, `pagedown`, `delete` and `escape`, none of
which Qt emits (it says `PgUp`, `PgDown`, `Del`, `Esc`). Those are kept as
aliases now, beside the spellings that actually turn up. The same probe measures
every hint against the Qt text it replaces, with `QTextLayout` rather than
`QFontMetrics`.

Not ported to `qt4/Kvantum4.cpp`, for the reasons in section 4.

---

## 9. Vibrant menu hints — done

macOS draws the secondary text of a menu — shortcuts, disabled entries,
separators — so that it *adds* light to the frosted surface instead of greying
out on top of it. Plain translucency can't do that: lowering the alpha of a
text drains its chroma and it turns muddy. What's wanted is `plusLighter`.

The blocker was thought to be that the blur is the compositor's, so Kvantum has
no way to read the pixels underneath and can't blend against them. **That was
the wrong conclusion** — the pixels are never needed. The trick, taken from the
dock's `menu/main.cpp` (`detailGlyphImage()`, which replicates a QtQuick
`MultiEffect` in software):

> Paint the glyphs into a **premultiplied** layer at a very low alpha, then push
> the colour channels *past* that alpha. A pixel of `rgb 106, a 8` is not a
> legal colour — but it is a legal premultiplied buffer value, and when the
> compositor does its ordinary source-over (`dst = src.rgb + dst.rgb*(1-src.a)`)
> it **adds 41% white while occluding only 3% of the backdrop**. The blur tints
> the letterforms because it is never covered. Additive blending, expressed as
> data rather than requested as an operation.

New `[General]` keys, all inert by default:

- **`menu_vibrancy`** (bool) — turns it on for shortcut hints, disabled entry
  labels (not their icons) and separators.
- **`menu_vibrancy_alpha`** (0–255, default `8`), **`menu_vibrancy_brightness`**
  (default `8.8`), **`menu_vibrancy_contrast`** (default `7.0`) — the same three
  numbers as the dock and `MacWhiteLabel.qml`, so a value tuned in one place can
  be copied to the other verbatim.

`vibrancyFactor()` in `rendering.cpp` is the `MultiEffect` stage
`rgb = (rgb - 0.5a)(1+contrast) + 0.5a + brightness*a` solved per channel, which
leaves a factor of the colour alone. The dock's shortcut (`rgb = gain*a`) is the
white case of it — verified: white gives exactly `rgb 106` at `a 8`. Because it
is per channel, `menu_shortcut_color` and `menu_separator_color` keep working;
a warm tint yields `(106, 93, 80)` instead of neutral.

**Compute the light from the unrounded coverage.** The layer's alpha is a very
small integer — 8 for an opaque colour at the default — and the factor
multiplies it by more than ten, so rounding the alpha *first* magnifies half a
unit of it into fourteen units of brightness. That is not theoretical: a white
separator at `#FFFFFF2E` and `#FFFFFF30` came out at rgb 13 and 27, with
`2A`–`2F` all collapsed onto 13. Both the stored alpha and the light are now
worked out from the unrounded product, which gives 18,18,18,19,19,20,20,20,21,
21,22 across that same range. For the same reason the glyphs are drawn *opaque*
and scaled afterwards: drawing them at alpha 8 would quantise the antialiasing
into eight steps. An opaque colour still lands on the dock's rgb 106 exactly.

**Two things to know before tuning:**

- **The blit uses `CompositionMode_Plus`, and must.** The raster engine's
  source-over adds a premultiplied source with a plain packed 32-bit add,
  assuming no channel exceeds its alpha — which is exactly what this layer does
  on purpose. Over a light background a channel overflows into its neighbour: a
  destination of 250 came out at **92**, i.e. the text goes dark instead of
  bright. `Plus` saturates at 255 and is the same operation. The dock never hit
  this because its destination is always transparent.
- **The effect is capped by the menu background's own alpha.** Measured onto a
  panel: at alpha 0 the pixel survives as `(106,106,106, a 8)` — full vibrancy,
  backdrop through the letters. At 60 it is still superluminant
  `(115,115,115, a 66)`. By 153 it is `(129,129,129, a 156)` — ordinary added
  light, no bleed-through. A theme wanting the real thing must keep its menu
  background transparent and let the compositor do the frosting.
- Since `Plus` only ever adds, a *dark* vibrant colour still brightens: black at
  these settings lays down `rgb 42`, because the contrast factor stays positive
  at `c = 0`. Vibrancy is for light-on-dark hints; it can't darken.

### One hint colour, opacity as the only control

Vibrancy went on the disabled labels from the start, but they still came out
whiter than the tinted shortcuts, because **the colour was never the hint's**.
A disabled label takes `renderLabel()`'s `state == 0` branch, which does
`normalColor.setAlpha(102)` on `lspec.normalColor` — the theme's *label* colour
at 40%. So the ladder was four rungs deep: label, hint, disabled label (40% of
the label colour, untinted), disabled hint. Setting the disabled colour to the
shortcut's tint couldn't fix it, because that hardcoded 0.4 is applied after,
and a disabled item's shortcut skipped `menu_shortcut_color` entirely.

- **`menu_disabled_opacity`** (0–1, default `-1` = the old behaviour). When set,
  a disabled entry **and its shortcut** are drawn in the hint colour
  (`menu_shortcut_color`, else the disabled text colour) at that opacity, and in
  nothing else. Two rungs remain: what is a label, and what is a hint.

The mechanism is worth knowing, because it looks odd in the code: after dimming
the hint colour into `lspec.normalColor`, the item is passed to `renderLabel()`
as `labelState = 1`, i.e. *normal*. That is deliberate — its disabled path would
otherwise impose the 40% of the label colour that this key exists to remove.
`state` itself stays 0, so the icon still renders disabled and the vibrancy flag
still keys off the real state.

This reverses the `state != 0` guard added in section 4 — but only when the key
is set. Without it, a disabled entry keeps exactly the path it always had.

**`CE_MenuItem` draws its label in two places**, and anything done to one has to
be done to the other: `opt->icon.isNull() || iconlessMenu` takes an early branch
with its own `renderLabel()` call, and entries *with* an icon take the one after
it. The iconless branch is the common one — most entries have no icon — so a
change made only to the second looks like it did nothing at all. Both this key
and the vibrancy flag were missed there at first, which is exactly how it
presented: shortcuts obeyed the theme while disabled labels stayed at the
hardcoded 40%.

With vibrancy on, the opacity scales the layer's alpha (8 → 8 × opacity), so
brightness falls off linearly and the chroma is untouched.

### The separator, drawn rather than fetched

`drawMenuSeparator()` already drew the line manually whenever
`menu_separator_color` was set (the SVG element is the fallback), so this was
geometry, not new machinery:

- **`menu_separator_thickness`** (px, default `0`) — `0` keeps the old single
  device pixel exactly, including its snapping; a set value is centred on the
  row's middle instead.
- With `spread_menuitems` **on**, the line still reaches the menu's borders.
  With it **off**, it now spans the item's content — from 2px before the column
  an item starts with (check mark, icon or text, whichever comes first) to 2px
  after the end of the shortcut hint — clamped to the row. That extent is
  `labelRect(option->rect, fspec, lspec)` grown by 2px, which is the same
  rectangle the label and the hint are laid out in, so it tracks them.

---

## 10. Sync the blur mask's corner radius with the theme — **not started**

The compositor masks a menu's blurred backdrop with `MenuRadius`
(`[Effect-better-blur-dx]` in `kwinrc`), and the style paints the menu with
`menu_radius` (the theme's kvconfig). Nothing keeps the two equal, so they drift
silently: a `menu_radius` bumped to 30 left the blur at the configured 8, and the
two had already been 9 against 8 before anyone changed either. Only the style's
value is visible while editing a theme, and the mismatch shows as blur that
leads or lags the painted corner.

The split itself is settled and stays (see §1): there's no Wayland protocol for a
client to hand its corner radius over, `window()->borderRadius()` is only ever
set by decorations, and deriving the radius from the blur region was rejected
because the region is integer-quantized and carries Kvantum's `radius + 1`
margin. So this is about removing the *hand-copying*, not about sending the
value at runtime.

**Sketch.** In `BBDX::WindowManager::reconfigure()`, when `MenuRadius` is unset
(as opposed to explicitly `0`, which means "leave menus alone"), read the active
Kvantum theme and take its `menu_radius`:

1. `~/.config/Kvantum/kvantum.kvconfig` → `[General] theme=`
2. `~/.config/Kvantum/<theme>/<theme>.kvconfig` → `[General] menu_radius=`
   (falling back to the installed theme dir, then to leaving menus unmasked)
3. clamp as `menuRadius()` already does, `[0, 64]`

An explicit `MenuRadius` keeps winning, so nothing about the current setup
changes until the key is removed.

**Cost to weigh before doing it.** It puts a Kvantum-specific config path and
file format inside a general-purpose KWin effect, and it only refreshes on
`reconfigureEffect` — editing the theme still needs a reconfigure, so this
removes a *wrong value*, not a manual step. A `KDirWatch` on the theme file would
remove the step too, at the cost of a watcher the effect otherwise doesn't need.

**Where.** `~/Desktop/kwin-effects-better-blur-dx-2.2.0`, branch
`feat/settings-ui-latest` — `src/window_manager.cpp` (`reconfigure`) and the
`MenuRadius` comment in `src/blur.kcfg`. Nothing in this repo changes.

Until then, keep them equal by hand:

```sh
kwriteconfig6 --file kwinrc --group Effect-better-blur-dx --key MenuRadius <menu_radius>
qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.reconfigureEffect better_blur_dx
```

---

## 11. Liquid Glass outline — done (2026-11-20), **not yet deployed**

`menu_outline_style=glass` replaces the double outline with the glass of the
dock's Grid panel (Surfboard, `~/dev/svelte-dock`,
`stacks/native/tooltippaint.cpp`, `Paint::bellRim`): a crisp rim and a soft glow
*added* to the menu surface's colour channels with its alpha untouched
(plus-lighter, like the vibrant hints), over a dark ring that is fainter along
the top and bottom than at the sides. The reference look is the user's Grid
screenshot; macOS 26/27 menus differ mainly because their blur is more
see-through.

**Port, not copy.** The dock strokes contour bands with cairo and reads them
back; here each device pixel's light comes from its distance to the menu's
rounded rectangle, with the profile averaged over the pixel and multiplied by
the dock's band overlap (`(step + 0.5) / step`), so the dock's numbers carry
over. Measured against the Grid on the same 2x screen: rim +90/+36 over the
fill vs the Grid's +60/+41, glow +13 fading over ~20 logical px vs +11.

**What differs from the Grid on purpose.** The Grid fades its side rim to zero
at mid-height (`kSideRim * |2t - 1|`); a macOS menu keeps a faint one, so
`menu_glass_side_rim_middle` (0.15) sets a floor and
`menu_glass_side_rim_curve` the shape between it and `menu_glass_side_rim`.
The dock's hard-coded constants (`kBellEnds`, `kSideRim`, `kGlowFalloff`) are
keys here too.

**Where it lives.**
- The light is baked into the cached per-size panel pixmap
  (`menuPanelPixmap` → `addMenuGlassLight`), so glass forces the pixmap path.
- The ring is the outer outline tile band with a per-column side-emphasis
  factor (a fixed-pixel ramp, so the 9-slice tiles stay valid); the inner
  outline is skipped.
- `drawMenuOutlineOverItem` adds the rim alone (no glow) over a highlight that
  reaches the border, from a layer with alpha 0 composited with `Plus`.

**Verified** with the offscreen probes (menu and combo popup), scale factors
1–3 including 1.25/1.5/1.75/2.5: no light outside the shape, no doubling of the
rim or ring in combo popups, rim redrawn over a spread opaque highlight. An
uncached panel costs ~2 ms more at 2x and ~8 ms at 3x.

**To deploy:** `sudo cmake --install build`, then set the keys in the theme
(see `Kvantum/doc/Theme-Config`, `menu_outline_style` and `menu_glass_*`) and
restart the app (or plasmashell for global-menu/Chromium menus).

---

## 12. Squircle corners, and the dock's root menu in glass — done (2026-11-20)

**Squircle.** `menu_squircle_k` takes the dock's "Squircle character" (cubic
handle k; 0.5523 = circle). The menu is drawn as the superellipse whose
midpoint is the cubic's, `n = -ln 2 / ln((4 + 3k) / 8)`, because that is exactly
the curve and the mapping Better Blur DX uses (`MenuSquircle`, with
`SquircleExponent`, which Surfboard derives from the plate's k the same way:
0.757 → 2.8465). `menuCornerPath` replaces `addRoundedRect` in
`cutMenuCorners`, so shadow, outlines and panel follow; the glass light uses
the superellipse distance divided by its gradient length. Measured on the
diagonal at 2x, radius 9: body edge 3.9 px in (3.89 expected) vs 5.3 for the
circle (5.27).

**Blur.** Kvantum menus get the global `SquircleExponent`, so set
`menu_squircle_k` to the plate's k, and in `kwinrc`
`[Effect-better-blur-dx] MenuSquircle=true`. A different k for menus would
need a `MenuSquircleExponent` key in the effect (not done).

**The dock's root menu was never Kvantum's.** Surfboard's pointed root menu
(`~/dev/svelte-dock/menu`) hides `PE_PanelMenu` and paints its own body from
the theme's dual-outline keys (`PointedMenu::Frame::fromTheme`), which is why
glass didn't reach it; its submenus are Kvantum's. It now reads
`menu_outline_style`, the `menu_glass_*` keys and `menu_squircle_k`, and paints
a glass body with the dock's own painter (`stacks/native/tooltippaint.cpp`,
Grid rules, light through the pointer). The painter grew the bell/side/falloff/
colour knobs as `Paint` fields whose defaults are its old constants — every
dock surface renders byte for byte as before. The helper publishes the
corner exponent for `surfboard-menu` with kind `inherit` (`setSurfaceShape`):
the submenus share that app id and must not become pointed.

---

## 13. The "exploded" blur of a one-item menu — fixed (2026-11-22), **not yet deployed**

A menu or combo popup with a single entry showed a second, inset box inside
itself: the ends looked more opaque than the middle, with a hard vertical
edge about 14 logical px in from each end, and at a larger radius a doubled
outline. It looked like the compositor's blur was the wrong shape, and two
sessions chased it there first:

- **Not the refraction lens.** A per-axis cap on the lens of Better Blur RX
  (uncommitted in that repo) fixes a real fold on wide surfaces, but the box
  stayed with `RefractionStrength=0`.
- **Not the blur's downsampling** either, though it fades at `BlurStrength=2`
  over a striped backdrop. Over a *solid* colour the box was still there, and
  the blur of a uniform field is uniform whatever happens at its edges.

**Cause.** It was in Kvantum's own pixels (offscreen grab): the background
alpha is 97 (`#…61`) in the middle but ramps 101 → 126 towards each end and
drops back to 97 in one step. That was the rendered shadow. Its corner tiles
are `depth + max(frame, menu_radius) + shadow radius` wide (20 + 30 + 20 = 70
device px for Rancho at 2x), and a one-item menu with its shadow is only 126
px tall. Below two corner tiles, `drawShadowTiles()` squeezed the whole tile
image into the bounds, 2.4x wider and a bit shorter, so the shadow and the
rounded hole cut out of it reached ~28 px into both ends of the menu. The
outline tiles had the same fallback. Below about 70 logical px of height,
every menu was affected. That's why it showed with one item only, and only
since the rendered shadows.

**Fix.**
- `drawShadowTiles()` no longer stretches. Along an axis where the corner
  tiles don't fit, they meet halfway and each keeps the half next to its own
  end.
- `menuShadowTiles()` and `menuOutlineTiles()` take the menu's device size.
  Along such an axis they build the shape as long as the menu itself. The
  shadow then has both corners shading it, and the corner radius gets the
  same limit to half the menu that the panel gets (`menuCornerPath`). Cropped
  tiles from a longer menu would show neither. The size is part of the cache
  key, but only for those short menus.

**Verified** with the offscreen probes:
- One-item menu at scale factors 1–3, fractional ones included: the alpha
  next to both ends equals the background exactly. It was off by 30–33
  before.
- The side shadow is now outside the body. Before, there was almost none.
- 2- and 6-item menus are byte-identical to the installed build.
- `menu_radius=24` (wider than half the menu): outline pixels stay within
  5.4 px of the panel edge, against 16.6 px before (the doubled outline).
- The one-entry combo popup lost its box too.
- The Qt5 twin compiles.

Surfboard's root menu renders its shadow at full size (`renderShadow` in
`menu/main.cpp`) and never had this.

**To deploy:** `sudo cmake --install build`, then restart the app that owns
the menu (plasmashell for tray and global-menu menus, `surfboard-menu` for
the dock's submenus).

---

## 14. Concentric highlight, and the menu's own lens corner — done (2026-11-22), **not yet deployed**

**Highlight.** With `menu_highlight_concentric=true`, the highlight's corners
share their centres with the menu's corners. Their radius is the one the menu
is cut with (`menu_radius` × scale, at most half the menu, as in
`menuCornerPath`) minus the gap an *end* item gets, in device pixels: `askedH +
pushedH` beside the sides, and `askedTop/askedBottom + pushedV` above and
below, the same numbers `drawMenuHighlight` already places those edges with.
The shape is a superellipse of `menu_squircle_k` (`menuHighlightPath`, which
traces corners like `menuCornerPath` but with radii per axis, and per top and
bottom). Every item gets the corners of an end item, so all highlights look
alike. Unequal gaps would make the radii differ by axis, and the centres
would still be shared. For Rancho the gaps are equal: 8 logical px both ways,
so the corners are 15 − 8 = 7.

This is the "same family, radius minus inset" concentricity of Apple's
continuous corners, not a parallel offset curve. The gap along the diagonal
is therefore about 11 % wider than along the edges (2^(1/2 − 1/n) at n =
2.85). An exact offset of a superellipse can form a cusp where its curvature
is tightest, which scaling avoids.

Verified with the offscreen probe and a theme copy without outlines or
shadow colour (geometry unchanged):
- Single, first and last items at 11 scale factors from 1 to 3: the menu's
  edge and the highlight's edge each lie within 0.13 px of a superellipse
  around the same centre.
- Middle items have pixel-identical corners.
- Without the key, highlighted and plain menus are byte-identical to the
  previous build.

**Surfboard's root.** The dock's pointed root sets `WA_X11NetWmWindowTypeMenu`
so that Kvantum's outline redraws fall outside its body, which makes
`menuPanelRect()` return the whole surface. Measured from there, the gaps
exceed the radius and the highlight came out square. The root now publishes
its body as the dynamic property `_kv_menu_body` (a `QRect` in its own
coordinates; `publishBodyRect()` in `~/dev/svelte-dock/menu/main.cpp`).
`drawMenuHighlight()` reads it, and nothing else does, so the outline redraws
are unchanged. Measured on the root at 2x: its first and last highlights lie
within 0.13 px of the concentric superellipse. The root's body itself is 0.27
px off the superellipse, because it draws cubic corners. Surfboard's menu
tests pass offscreen under Fusion and Kvantum.

**Lens.** Better Blur RX
(`~/Desktop/kwin-effects-better-blur-dx-2.2.0`) gave every surface's
refraction the global `RefractionCornerRadius`, snapped to steps of 6.67
(33 → 33.3 here, against a menu radius of 15). A menu (`usesMenuMask`) now
gets `MenuRadius`, unsnapped and in the logical units of the lens rect. With
`MenuSquircle`, it also gets the squircle exponent, measured with the mask's
own superellipse distance (`squircleRectangleDist` in `refraction*.frag`, the
formula of `rounded_corners.frag`). So the lens edge runs along the mask edge.
Other surfaces are unchanged.

The dock's pointed root menu is left out: its blur region carries the arrow
metadata, so its lens rect isn't the body. Keeping `MenuRadius` equal to
`menu_radius` (§10) now keeps the lens corner equal too.

---

## 15. Shadows that reserve nothing: `menu_shadow_compositor` — done (2026-11-25), **not yet deployed**

The rendered shadow lived in a margin of the menu's own surface. Under
Wayland that margin counted as part of the menu wherever it was placed. Menus
stayed `depth` away from screen edges, and every position needed correcting
by it. So shadows had to stay small and tight to keep placement sane.

The August conclusion (memory: Wayland shadow-margin limit) still stands for
the route it covered: `xdg_surface.set_window_geometry` can't be reached
through Qt. **This is a different route.** KDE's shadow protocol
(`KWindowShadow`, i.e. `org_kde_kwin_shadow`, `_KDE_NET_WM_SHADOW` on X11)
lets the compositor draw a client's shadow *outside* the window. Breeze's
menus use it.

**How.**
- With `menu_shadow_compositor=true`, under Wayland, with KF (Qt6, not
  `WITHOUT_KF`), `menuShadowReserve()` returns 0. It replaces the depth at
  the four places that reserve space:
  - `getMenuMargin()`
  - the `PM_MenuH/VMargin` metrics
  - the combo popup width
  - `getShadow()`
- So `menuShadow_`, `realMenuShadow_` and the `menu_shadow` property are all
  zero. Sizing, the ~30 position compensations in `eventFiltering.cpp` and
  the blur region all behave as they do for a shadowless theme, while the
  panel and outlines still take the rendered-shadow paths (the in-surface
  tiles get depth 0 and draw nothing).
- `MenuShadowHelper` (`style/shadow/`) gives every translucent menu and combo
  popup a `KWindowShadow`. It is made on `Show`, destroyed on `Hide` (the
  Wayland surface is rebuilt on every show), and remade on `Resize` when the
  size-dependent tiles change.
- Detached menus (`WA_X11NetWmWindowTypeMenu`, Surfboard's root) are
  skipped: they draw their own shadow.
- The tiles are `menuShadowTiles()` at a pixel ratio of 1, split as
  `drawShadowTiles()` splits them, with padding = depth.

**KWin's rules, measured with a live probe at 1.5x:**
- Padding is in logical pixels.
- One tile image pixel is one logical pixel; the image's dpr is ignored and
  KWin scales the tiles itself. Hence ratio 1.
- Tiles may overlap the window and are drawn behind it. Ours reach in by the
  corner radius plus the blur, with the menu cut out, so they fill the notches
  the rounded corners leave.

**Verified:**
- Live, a one-item menu opens at the same spot as before, with the shadow
  outside it.
- Asked to open almost at the bottom-right corner of a fullscreen board, the
  body ends **1 device px** from both screen edges (the AA rim), even at depth
  30. The installed build left 20 and 29 px at depth 10.
- Corners are clean.
- Offscreen, the surface is exactly the body (304×86 against 344×126). The
  menu's own pixels are identical. The only differences are alpha within 6 px
  of the edge: the shadow under the AA rim, which KWin now supplies.
- The Qt5 copy and a `WITHOUT_KF` Qt6 build compile.

**Surfboard.** The root keeps its own margin, because its shadow follows the
pointer and compositor tiles can't. Its submenu anchor correction (the
difference between Kvantum's reported margin and the root's) now applies when
negative too, drawing the submenu in by the root's margin. Its tests pass
under Fusion and Kvantum.

**Follow-ups (2026-11-25, after the first live use).**
- **Clearance.** Menus pushed against a screen edge now keep a small
  `menu_edge_clearance` (4 by default). It is reserved in the surface, so
  Kvantum's existing compensation puts the body exactly where asked
  everywhere else. Nothing is drawn in it; the compositor shadow starts at the
  body under it. Measured at the screen corner: 10 device px right and 12
  bottom at 1.5x, where it touched before.
- **Offsets.** With the compositor shadow, the offsets are limited to ±depth
  instead of `depth − radius`. A blur as large as the depth (Rancho: depth 64,
  radius 200 → 64) used to leave them no room at all. The tiles reach
  `radius + max |offset|`. Measured: `y_offset=12` moves the shadow from
  21.9/22.7 (above/below) to 0.2/28.4.
- **Surfboard widths.** The root's margin had grown to the theme's 64 px a
  side, and `setMaximumWidth(420)` capped the whole surface, margin included.
  Rows and the header ran up to 77 px past the body. The width limits now
  apply to the body. The root's margin is the shadow's reach, so it carries
  the same offsets as Kvantum's menus. The header's minimum width keeps its
  left padding on the right.

---

## 16. Faded scroll edges: `menu_scroll_fade` — done (2026-11-25), **not yet deployed**

A menu taller than the screen scrolls between two arrow rows, and Qt cut its
items where those rows begin (`QMenu::paintEvent` clips each item to its rect
minus the scroller rects). With `menu_scroll_fade=N`, `drawFadedMenuItem()`
draws an item near a shown arrow into a device-aligned layer, at the menu's
dpr so the highlight snapping and the vibrant text behave as usual. It fades
the layer's alpha row by row with a smoothstep, from 0 at the arrow row's outer
edge, through the row, to full N px past it. It then draws the layer through a
clip widened over the arrow rows, so content slides under them and Qt's arrow
lands on top. The panel underneath is untouched.

**Measured with Qt 6.12** (an 80-item menu, scroller height 16, vmargin 16):
- The scroller rows sit inside the vertical margin: the top one at
  `fw + vmargin`, the bottom one ending at `height − fw − vmargin`. The text
  of the cut row started exactly at 32 logical px.
- Which arrows are shown comes from `actionGeometry()` of the first and last
  visible items: Qt scrolls by moving their rects.
- Unscrolled, only the bottom fades; scrolled to the end, only the top.

**Refinements (2026-11-25, after a live look).**
- **The selected row fades only within the arrow row.** Qt's keyboard
  scrolling stops the selected row partly under the arrow (a stock quirk,
  visible with the hard clip too). Exempting it entirely left a hard cut on
  hover. Now it's drawn under the arrow row like the others, but its ramp is
  only the row's height, so the part outside the row stays readable.
- **The fade eases in and out.** It is full wherever something is hidden
  past an edge, but `menuFadeStrengths()` moves each end's strength linearly
  toward 0 or 1 over 160 ms (smoothstepped where it's used), so it comes in
  when scrolling starts and goes out at the ends. A menu shown anew starts at
  its targets (cleared on `QEvent::Show`). Measured: 30 ms after the first
  wheel step the fade band's text alpha is 15.7, settling to 9.5.
- **Tried and dropped: gliding the scroll steps.** Rows were drawn offset back
  to where they were and eased into place. Qt still hit-tests them where it
  put them, so hovering selected a different row from the one drawn there,
  and Qt then scrolled to keep that row visible. The result was elastic
  snapping, and the last row was out of reach. Qt's partial repaints (hover
  changes, scroll steps) also left blank rows until the next full frame.
  Smooth pixel scrolling needs QMenu to scroll by pixels itself; its scroll
  offset is private.

**Second live round (2026-11-25).**
- **The wheel: a stock Qt bug.** `QMenu::wheelEvent` scrolls one row per
  event, up if `angleDelta().y() > 0` and *down otherwise*. Measured: a zero
  delta and a horizontal delta each scrolled a row down, and a ±15 touchpad
  step scrolled a whole row. Touchpad gestures therefore drifted down and
  the top was hard to reach. Kvantum's menu filter now drops wheel events
  with no vertical delta and accumulates the rest: one row per 120, reset on
  a reversal and on `Show`. Measured: zero, horizontal and single ±15 deltas
  do nothing; 8 × −15 gives exactly one row. This applies whether or not the
  fade is on.
- **The band below the last row.** Qt never asks to draw a row whose top is
  below the lower arrow row's inner edge (or whose bottom is above the upper
  one's), even though it reaches into the margin beyond. Measured: rows
  1150–1177 were drawn, 1177–1204 never asked for. So the last row Qt asks
  for draws the skipped ones too, with options built as
  `QMenu::initStyleOption()` builds them: text plus shortcut, icon, check
  type, submenu, default, separator or section, enabled state, font. The
  fade now runs from the panel's own edge (`menuPanelRect()`), through the
  margin and the arrow row, to `menu_scroll_fade` px past it, so content
  reaches the edge.

**No arrows with the fade.** The fade itself shows that there is more to
scroll to, so `CE_MenuScroller` draws nothing for a faded QMenu. The arrow
rows stay, since Qt scrolls while they are hovered. Combo popups aren't faded
and keep their arrows.

Default 0 changes nothing. The Qt5 copy compiles.

---

## Notes for whoever picks this up

- The style sources are **duplicated by hand**: every change to
  `Kvantum/style/*.cpp|h` needs the same change in `Kvantum/style/qt5/*5.cpp|h`.
  The Qt5 copy uses older spellings (`QLatin1String` for `KL1`, `QStringLiteral`
  for `KSL`, `associatedWidgets()` for `associatedObjects()`).
- Only Qt6 is configured in `build/`, so a green build there does not prove the
  Qt5 copy is correct. The Qt5 development packages *are* installed, though, so
  the twin can be compiled in a throwaway directory:
  `cmake -S Kvantum -B /tmp/qt5build -DENABLE_QT5=ON && cmake --build /tmp/qt5build -j$(nproc)`.
- Build the style with `cmake --build build -j$(nproc)`.
- Menu popups can't be screenshotted on this machine; use the offscreen
  `QMenu`/`QComboBox` grab harness instead.
- `menu_shadow_depth` reserving its space inside the menu surface is a settled
  dead end under Wayland — don't re-investigate.

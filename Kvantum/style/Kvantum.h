/*
 * Copyright (C) Pedram Pourang (aka Tsu Jan) 2014-2025 <tsujan2000@gmail.com>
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

#ifndef KVANTUM_H
#define KVANTUM_H

#include <QCommonStyle>
#include <QMap>
#include <QItemDelegate>
#include <QAbstractItemView>
#include <QToolButton>
#include <QTextOption>
#include <QPointer>
#include <QElapsedTimer>

#include "shortcuthandler.h"
#include "drag/windowmanager.h"
#include "themeconfig/ThemeConfig.h"
#include "blur/blurhelper.h"
#if !defined NO_KF
#include "shadow/menushadowhelper.h"
#endif
#include "animation/animation.h"

// definitions shared by source files
#define SLIDER_TICK_SIZE 5 // 10 at most
#define ANIMATION_FRAME 40 // in ms

QT_BEGIN_NAMESPACE
class QSvgRenderer;
class QLineEdit;
QT_END_NAMESPACE

namespace Kvantum {

/*#if QT_VERSION >= 0x050000
template <typename T> using KvPointer = QPointer<T>;
#else
template <typename T> using KvPointer = QWeakPointer<T>;
#endif*/

// Used only to give appropriate top and bottom margins to
// combo popup items (adapted from the Breeze style plugin).
class KvComboItemDelegate : public QItemDelegate
{
  Q_OBJECT

  public:
    KvComboItemDelegate(int margin, QAbstractItemView *parent) :
      QItemDelegate(parent),
      proxy_(parent->itemDelegate())
    {
      margin_ = margin;
    }

    virtual ~KvComboItemDelegate() {}

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
    {
      if (proxy_)
        proxy_.data()->paint(painter, option, index);
      else
        QItemDelegate::paint(painter, option, index);
    }

    virtual QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
    {
      QSize size(proxy_ ? proxy_.data()->sizeHint(option, index)
                        : QItemDelegate::sizeHint(option, index));
      if (size.isValid())
        size.rheight() += 2*margin_;
      return size;
    }

  private:
    //KvPointer<QAbstractItemDelegate> proxy_;
    QPointer<QAbstractItemDelegate> proxy_;
    int margin_;
};

class Style : public QCommonStyle {
  Q_OBJECT
  Q_CLASSINFO("X-KDE-CustomElements","true")

  public:
    Style(bool useDark);
    ~Style();

    void polish(QWidget *widget);
    void polish(QApplication *app);
    void polish(QPalette &palette);
    void unpolish(QWidget *widget);
    void unpolish(QApplication *app);
    QPalette standardPalette() const;

    virtual bool eventFilter(QObject *o, QEvent *e);

    virtual int pixelMetric(QStyle::PixelMetric metric,
                            const QStyleOption *option = nullptr,
                            const QWidget *widget = nullptr) const;
    virtual QRect subElementRect(QStyle::SubElement element,
                                 const QStyleOption *option,
                                 const QWidget *widget = nullptr) const;
    virtual QRect subControlRect(QStyle::ComplexControl control,
                                 const QStyleOptionComplex *option,
                                 QStyle::SubControl subControl,
                                 const QWidget *widget = nullptr) const;
    QSize sizeFromContents(QStyle::ContentsType type,
                           const QStyleOption *option,
                           const QSize &contentsSize,
                           const QWidget *widget = nullptr) const;

    virtual void drawPrimitive(QStyle::PrimitiveElement element,
                               const QStyleOption *option,
                               QPainter *painter,
                               const QWidget *widget = nullptr) const;
    virtual void drawControl(QStyle::ControlElement element,
                             const QStyleOption *option,
                             QPainter *painter,
                             const QWidget *widget = nullptr) const;
    virtual void drawComplexControl(QStyle::ComplexControl control,
                                    const QStyleOptionComplex *option,
                                    QPainter *painter,
                                    const QWidget *widget = nullptr) const;
    virtual int styleHint(QStyle::StyleHint hint,
                          const QStyleOption *option = nullptr,
                          const QWidget *widget = nullptr,
                          QStyleHintReturn *returnData = nullptr) const;
    virtual QStyle::SubControl hitTestComplexControl(QStyle::ComplexControl control,
                                                     const QStyleOptionComplex *option,
                                                     const QPoint &position,
                                                     const QWidget *widget = nullptr) const;

    virtual QPixmap generatedIconPixmap(QIcon::Mode iconMode,
                                        const QPixmap &pixmap,
                                        const QStyleOption *option) const;

    virtual void drawItemText(QPainter *painter, const QRect &rect, int flags,
                              const QPalette &pal, bool enabled, const QString &text,
                              QPalette::ColorRole textRole = QPalette::NoRole) const;

    virtual void drawItemPixmap(QPainter *painter, const QRect &rect,
                                int alignment, const QPixmap &pixmap) const;

    QIcon standardIcon(QStyle::StandardPixmap standardIcon,
                       const QStyleOption *option = nullptr,
                       const QWidget *widget = nullptr) const;

    enum CustomElements {
      CE_Kv_KCapacityBar = CE_CustomBase + 0x00FFFF00,
    };

  private:
    /* For handling disabled icons with all icon engines: */
    enum KvIconMode {
      Normal,
      Selected,
      Active,
      Disabled,
      DisabledSelected
    };

    /* Set up a theme with the given name. If there is no name,
       the default theme will be used. If the config or SVG file of
       the theme is missing, that of the default theme will be used. */
    void setTheme(const QString &baseThemeName, bool useDark);

    /* Use the default config. */
    void setBuiltinDefaultTheme();

    /* Set theme dependencies. */
    void setupThemeDeps();

    /* Render the element from the SVG file into the given bounds. */
    bool renderElement(QPainter *painter,
                       const QString &element,
                       const QRect &bounds,
                       int hsize = 0, int vsize = 0, // pattern sizes
                       bool usePixmap = false // first make a QPixmap for drawing
                      ) const;
    /* Render the (vertical) slider ticks. */
    void renderSliderTick(QPainter *painter,
                          const QString &element,
                          const QRect &ticksRect,
                          const int interval,
                          const int available,
                          const int min,
                          const int max,
                          bool above, // left
                          bool inverted) const;

    /* Return the state of the given widget. */
    QString getState(const QStyleOption *option, const QWidget *widget) const;
    /* Return the frame spec of the given widget from the theme config file. */
    frame_spec getFrameSpec(const QString &widgetName) const {
      return settings_->getFrameSpec(widgetName);
    }
    /* Return the interior spec of the given widget from the theme config file. */
    interior_spec getInteriorSpec(const QString &widgetName) const {
      return settings_->getInteriorSpec(widgetName);
    }
    /* Return the indicator spec of the given widget from the theme config file. */
    indicator_spec getIndicatorSpec(const QString &widgetName) const {
      return settings_->getIndicatorSpec(widgetName);
    }
    /* Return the label (text+icon) spec of the given widget from the theme config file. */
    label_spec getLabelSpec(const QString &widgetName) const;
    /* Return the size spec of the given widget from the theme config file */
    size_spec getSizeSpec(const QString &widgetName) const {
      return settings_->getSizeSpec(widgetName);
    }

    /* Generic method that draws a frame. */
    void renderFrame(QPainter *painter,
                     const QRect &bounds, // frame bounds
                     frame_spec fspec, // frame spec
                     const QString &element, // frame SVG element (basename)
                     int d = 0, // distance of the attached tab from the edge
                     int l = 0, // length of the attached tab
                     int f1 = 0, // width of tab's left frame
                     int f2 = 0, // width of tab's right frame
                     int tp = 0, // tab position
                     bool grouped = false, // is among grouped similar widgets?
                     bool usePixmap = false, // first make a QPixmap for drawing
                     bool drawBorder = true // draw a border with maximum rounding if possible
                    ) const;

    /* Generic method that draws an interior. */
    bool renderInterior(QPainter *painter,
                        const QRect &bounds, // frame bounds
                        const frame_spec &fspec, // frame spec
                        const interior_spec &ispec, // interior spec
                        const QString &element, // interior SVG element
                        bool grouped = false, // is among grouped similar widgets?
                        bool usePixmap = false // first make a QPixmap for drawing
                       ) const;

    /* Draw the menu shape into an image of "size" device pixels and make
       an opaque silhouette of it, to be used for shadows and outlines. */
    QImage menuShapeMask(const frame_spec &fspec, const interior_spec &ispec,
                         const QSize &size, const QRect &body, qreal pixelRatio) const;
    /* Make the 9 tiles of a real (blurred) shadow of the menu shape.
       The tiles are cached, their corners being (frame width + radius + depth) wide.
       "menuSize" is the size of the menu, without its shadow, in device pixels:
       along an axis where it can't hold two corner tiles, the tiles are made
       for that length. */
    QPixmap menuShadowTiles(const frame_spec &fspec, const interior_spec &ispec,
                            int depth, qreal pixelRatio,
                            int *cornerSize = nullptr,
                            const QSize &menuSize = QSize()) const;
    /* Make the 9 tiles of the menu outlines, which are the bands between the
       menu silhouette and its eroded copies. Also cached; "menuSize" is used as
       with the shadow tiles. */
    QPixmap menuOutlineTiles(const frame_spec &fspec, const interior_spec &ispec,
                             qreal pixelRatio,
                             int *cornerSize = nullptr, int *padding = nullptr,
                             const QSize &menuSize = QSize()) const;
    /* Make a cached pixmap of the menu panel, of the given size in device
       pixels, so that its frame has no seams with a fractional scale factor. */
    QPixmap menuPanelPixmap(const frame_spec &fspec, const interior_spec &ispec,
                            const QSize &dev, qreal pixelRatio) const;
    /* Whether the menu has outlines to draw; in a glass menu, the inner one is
       replaced by the light of the glass. */
    bool hasMenuOutlines() const;
    /* Add the light of a glass menu ("menu_outline_style=glass") to the color
       channels of "img", whose pixel (0,0) is at "origin" in a menu of
       "menuDev" device pixels: its glow and rim on the surface of the menu,
       where the alpha is kept, or only its rim in a transparent layer that is
       added over a menu item. */
    void addMenuGlassLight(QImage &img, const QPoint &origin, const QSize &menuDev,
                           qreal pixelRatio, bool onSurface) const;
    /* Draw the menu outlines inside the given menu rectangle, the outer one
       being its outermost ring, in logical or in device pixels. */
    void drawMenuOutline(QPainter *painter, const QRect &bounds) const;
    void drawMenuOutline(QPainter *painter, const QRect &devBounds,
                         qreal pixelRatio) const;
    /* Draw the outlines again over a menu item that covers them, clipped to it,
       so that the item can reach the borders of the menu. */
    void drawMenuOutlineOverItem(QPainter *painter, const QRect &itemRect,
                                 const QWidget *widget) const;
    /* The borders of the menu (or combo popup) that draws the given item, in the
       coordinates of the painter that draws it and without the margin that a
       shadow reserves. It is what the space at the ends of the popup is measured
       from. Returns false if the widget doesn't have such a popup. */
    bool menuPanelRect(const QWidget *widget, QRect &R,
                       bool *hasShadow = nullptr,
                       bool *translucent = nullptr) const;
    /* Draw the highlight of a menu item and a menu separator without any SVG
       element, so that they can reach the borders of a menu with spread items
       and have a corner radius of their own. */
    void drawMenuHighlight(QPainter *painter, const QRect &bounds,
                           const QColor &color, const QWidget *widget) const;
    void drawMenuSeparator(QPainter *painter, const QRect &bounds,
                           const QColor &color) const;
    /* Draw a separator item of a menu: with the color the theme named for it,
       aligned with the contents of the items, or else with the SVG element. */
    void drawMenuSeparatorItem(QPainter *painter, const QRect &bounds,
                               const frame_spec &fspec, const label_spec &lspec,
                               const indicator_spec &dspec,
                               const QWidget *widget, bool combo) const;
    /* The color of a menu hint, which a section heading is drawn with too. */
    QColor menuHintColor() const;
    /* Draw the heading of a menu section, in place of the separator that
       carries it (-> QMenu::addSection). */
    void drawMenuSection(QPainter *painter, const QRect &bounds,
                         const QFont &base, const QString &text,
                         const frame_spec &fspec, const label_spec &lspec) const;

    /* Draw a menu (or combo popup) panel with a rendered shadow around it.
       The shadow occupies the margin that "realMenuShadow_" reserves. */
    void drawShadowedMenuPanel(QPainter *painter, const QRect &bounds) const;
    /* Draw a menu panel that has no rendered shadow but should have the corner
       radius of the theme. Returns false if there is no such radius. */
    bool drawRoundedMenuPanel(QPainter *painter, const QRect &bounds,
                              const frame_spec &fspec,
                              const interior_spec &ispec) const;

    /* Generic method that draws an indicator. */
    bool renderIndicator(QPainter *painter,
                         const QRect &bounds, // frame bounds
                         const frame_spec &fspec, // frame spec
                         const indicator_spec &dspec, // indicator spec
                         const QString &element, // indicator SVG element
                         Qt::LayoutDirection ld = Qt::LeftToRight,
                         Qt::Alignment alignment = Qt::AlignCenter,
                         int vOffset = 0) const;

    /* Generic method that draws a label (text and/or icon) inside the frame. */
    void renderLabel(
                     const QStyleOption *option,
                     QPainter *painter,
                     const QRect &bounds, // frame bounds
                     const frame_spec &fspec, // frame spec
                     const label_spec &lspec, // label spec
                     int talign, // text alignment
                     const QString &text,
                     QPalette::ColorRole textRole, // text color role
                     int state = 1, // widget state (0->disabled, 1->normal, 2->focused, 3->pressed, 4->toggled)
                     bool isInactive = false,
                     const QPixmap &px = QPixmap(), // should have the correct size with HDPI
                     QSize iconSize = QSize(0,0),
                     const Qt::ToolButtonStyle tialign = Qt::ToolButtonTextBesideIcon, // relative positions of text and icon
                     bool centerLoneIcon = true, // centered icon with empty text?
                     bool vibrant = false // add the text to its surface (see drawVibrantText)
                    ) const;

    /* Draws a text that adds itself to what is under it instead of covering it,
       as macOS does over a frosted surface (see "menu_vibrancy"). */
    void drawVibrantText(QPainter *painter, const QRect &rect, int talign,
                         const QString &text, const QColor &color) const;
    /* The same, for a solid rectangle -- a menu separator. */
    void drawVibrantFill(QPainter *painter, const QRectF &rect, const QColor &color) const;
    /* Draws the placeholder of a line edit in a menu -- a search field -- as
       a hint of the menu, over its panel (see PE_PanelLineEdit). */
    void drawMenuLineEditPlaceholder(const QLineEdit *lineEdit, const QStyleOption *option,
                                     QPainter *painter) const;

    /* Draws a focus rectangle. */
    void drawFocusRect(QPainter *painter, const QRect &rect, const QString &element) const;

    /* Draws the lineedit of an editable combobox. */
    void drawComboLineEdit(const QStyleOption *option,
                           QPainter *painter,
                           const QWidget *lineedit,
                           const QWidget *combo,
                           const QString &group,
                           bool fillInterior) const;

    /* Gets a pixmap with a proper size from an icon considering HDPI. */
    QPixmap getPixmapFromIcon(const QIcon &icon,
                              const KvIconMode iconmode,
                              const QIcon::State iconstate,
                              QSize iconSize) const;

    /* Returns a pixmap tinted by the highlight color. */
    QPixmap tintedPixmap(const QStyleOption *option,
                         const QPixmap &px,
                         const qreal tintPercentage) const;

    /* Returns a translucent pixmap for use with disabled widgets. */
    QPixmap translucentPixmap(const QPixmap &px,
                              const qreal opacityPercentage) const;

    /* Draws background of translucent top widgets. */
    void drawBg(QPainter *p, const QWidget *widget) const;

    /* Generic method to compute the ideal size of a widget. */
    QSize sizeCalculated(const QFont &font, // font to determine width/height
                         const frame_spec &fspec,
                         const label_spec &lspec,
                         const size_spec &sspec,
                         const QString &text,
                         const QSize iconSize,
                         const Qt::ToolButtonStyle tialign = Qt::ToolButtonTextBesideIcon // text-icon alignment
                        ) const;

    /* Return the remaining QRect after subtracting the frames. */
    QRect interiorRect(const QRect &bounds, const frame_spec &fspec) const;
    /* Return the remaining QRect after subtracting the frames and text margins. */
    QRect labelRect(const QRect &bounds, const frame_spec &f,const label_spec &t) const {
      return interiorRect(bounds,f).adjusted(t.left,t.top,-t.right,-t.bottom);
    }

    QWidget* getParent(const QWidget *widget, int level) const;
    /* Whether this menu lists applications and so shows their icons
       regardless of the "iconless_menu" hack. */
    bool menuHasAppIcons(const QWidget *widget) const;
    bool enoughContrast(const QColor &col1, const QColor &col2) const;
    QColor overlayColor(const QColor &bgCol, const QColor &overlayCol) const;

    /* Can an expanded border be drawn for this frame? */
    bool hasExpandedBorder(const frame_spec &fspec) const;
    /* Does a flat downward arrow exist? */
    bool flatArrowExists(const QString &indicatorElement) const;
    /* Do some elements (like checkbox/radio-buttons for menu/view-item) exit? */
    bool elementExists(const QString &elementName) const;

    /* Get the space before the first menu item or after the last one, the
       vertical margin that Qt gives both of its ends, and the part of that
       space which the margin doesn't give. */
    int getMenuInset(bool top) const;
    int getMenuVMargin() const;
    int getExtraMenuInset(bool top) const;
    /* The font of a menu section heading, made from the font of the menu. */
    QFont menuSectionFont(const QFont &base) const;
    /* Whether the heading of the section named by this text needs a rule over
       it, i.e. it is neither the first entry of the menu nor after a separator. */
    bool menuSectionNeedsRule(const QWidget *widget, const QString &text) const;
    /* Get menu margins, including its shadow. */
    int getMenuMargin(bool horiz) const;
    /* The space that a menu reserves for its shadow inside its own surface:
       the depth of the shadow, or nothing if the compositor draws the shadow
       outside the menu (-> compositorMenuShadow_). */
    int menuShadowReserve(const theme_spec &tspec) const;
    /* Draws an item of a scrolled menu that is near one of its scroll arrows
       through a layer that fades it out towards the arrow
       ("menu_scroll_fade"), and returns false if the item isn't faded. */
    bool drawFadedMenuItem(const QStyleOption *option, QPainter *painter,
                           const QWidget *widget) const;
    /* How far the fades at the two ends of a scrolled menu have come in
       (-> drawFadedMenuItem), as they ease in and out. */
    void menuFadeStrengths(const QWidget *menu, bool up, bool down,
                           qreal &upAmount, qreal &downAmount) const;
    void stepMenuFades() const;
    /* Get pure shadow dimensions of menus/tooltips (when compositing is available). */
    void getShadow(const QString &widgetName, int thicknessH, int thicknessV);
    void getShadow(const QString &widgetName, int thickness) {
      getShadow(widgetName,thickness,thickness);
    }

    /* If this menubar is merged with a toolbar, return the toolbar height! */
    int mergedToolbarHeight(const QWidget *menubar) const;
    /* Is this a toolbar that should be styled? */
    bool isStylableToolbar(const QWidget *w, bool allowInvisible = false) const;
    /* Get the stylable toolbar containing this widget. */
    QWidget* getStylableToolbarContainer(const QWidget *w, bool allowInvisible = false) const;
    /* Does a widget without interior SVG element have
       a high contrast with its container (toolbar/menubar)? */
    bool hasHighContrastWithContainer(const QWidget *w, const QColor color) const;

    /* Consider monochrome icons that reverse color when selected. */
    KvIconMode getIconMode(int state, bool isInactive, const label_spec &lspec) const;

    /* A solution for Qt5's problem with translucent windows.*/
    void setSurfaceFormat(QWidget *w) const;
    void setSurfaceFormat(const QWidget *w) const
    {
      setSurfaceFormat(const_cast<QWidget*>(w));
    }

    /* A method for forcing (push and tool) button text colors. */
    void forceButtonTextColor(QWidget *widget, QColor col) const;
    void forceButtonTextColor(const QWidget *widget, QColor col) const
    {
      forceButtonTextColor(const_cast<QWidget*>(widget), col);
    }

    /* Gets color from #rrggbbaa. */
    QColor getFromRGBA(const QString &str) const;

    /* Is the window of this widget inactive? */
    bool isWidgetInactive(const QWidget *widget) const;

    /* Used only with combo menus. */
    bool hasParent(const QWidget *widget, const char *className) const
    {
      if (!widget) return false;
      while ((widget = widget->parentWidget()))
      {
        if (widget->inherits(className))
          return true;
      }
      return false;
    }

    /* Find the kind of this tool-button among a group of tool-buttons (on a toolbar). */
    int whichGroupedTBtn(const QToolButton *tb, const QWidget *parentBar, bool &drawSeparator) const;

    /* The extra combo box width needed by frames and spacings. */
    int extraComboWidth(const QStyleOptionComboBox *opt, bool hasIcon) const;

    /* For transient scrollbars: */
    void startAnimation(Animation *animation) const;
    void stopAnimation(const QObject *target) const;

    /* Forcing palettes when needed: */
    void forcePalette(QWidget *widget, const QPalette &p) const;

    /* Checking whether dragging from buttons is enabled and in progress: */
    bool btnDragInProgress() const;

    /* These methods are for item views:*/
    QSize viewItemSize(const QStyleOptionViewItem *option, int role) const;
    void viewItemLayout(const QStyleOptionViewItem *opt,  QRect *checkRect,
                        QRect *pixmapRect, QRect *textRect, bool sizehint) const;
    QString calculateElidedText(const QString &text,
                                const QTextOption &textOption,
                                const QFont &font,
                                const QRect &textRect,
                                const Qt::Alignment valign,
                                Qt::TextElideMode textElideMode,
                                int flags,
                                bool lastVisibleLineShouldBeElided,
                                QPointF *paintStartPosition) const;
    void viewItemDrawText(QPainter *p, const QStyleOptionViewItem *option, const QRect &rect) const;
    void drawViewItem(const QStyleOption *option,
                      QPainter *painter,
                      const QWidget *widget) const;
    bool isViewItemCached(const QStyleOptionViewItem &option) const {
        return cachedOption_ != nullptr
               && (option.widget == cachedOption_->widget
                   && option.index == cachedOption_->index
                   && option.state == cachedOption_->state
                   && option.rect == cachedOption_->rect
                   && option.text == cachedOption_->text
                   && option.direction == cachedOption_->direction
                   && option.displayAlignment == cachedOption_->displayAlignment
                   && option.decorationAlignment == cachedOption_->decorationAlignment
                   && option.decorationPosition == cachedOption_->decorationPosition
                   && option.decorationSize == cachedOption_->decorationSize
                   && option.features == cachedOption_->features
                   && option.icon.isNull() == cachedOption_->icon.isNull()
                   && option.font == cachedOption_->font
                   && option.viewItemPosition == cachedOption_->viewItemPosition);
    }

  private slots:
    void forgetPopupOrigin(QObject *o);

    void forgetMovedMenu(QObject *o);

    void setAnimationOpacity();
    void setAnimationOpacityOut();

    /* Removes a widget from the list of translucent ones. */
    void noTranslucency(QObject *o);

    /* Removes a button from all special lists. */
    void removeFromSet(QObject *o);

    void removeAnimation(QObject *animation); // For transient scrollbars

  private:
    QSvgRenderer *defaultRndr_, *themeRndr_;
    ThemeConfig *defaultSettings_, *themeSettings_, *settings_;

    QString xdg_config_home;

    QTimer *opacityTimer_, *opacityTimerOut_;
    mutable int animationOpacity_, animationOpacityOut_; // A value >= 100 stops state change animation.
    /* The start state for state change animation */
    mutable QString animationStartState_, animationStartStateOut_;
    /* The widget whose state change is animated */
    QPointer<QWidget> animatedWidget_, animatedWidgetOut_;
    QHash<QWidget*, QPointer<QWidget>> popupOrigins_;

    /* List of menus that are moved because of their shadows. */
    QSet<const QWidget*> movedMenus_;

    /* List of windows, tooltips and menus that are (made) translucent */
    QSet<const QWidget*> translucentWidgets_;
    mutable QSet<QWidget*> forcedTranslucency_;

    ShortcutHandler *itsShortcutHandler_;
    WindowManager *itsWindowManager_;
    BlurHelper *blurHelper_;
#if !defined NO_KF
    /* Hands menu shadows to the compositor (-> compositorMenuShadow_). */
    MenuShadowHelper *menuShadowHelper_;
#endif

    /* The general specification of the theme */
    theme_spec tspec_;
    /* The hacking specification of the theme */
    hacks_spec hspec_;
    /* The color specification of the theme */
    color_spec cspec_;
    /* All general info about tabs */
    bool hasActiveIndicator_, joinedActiveTab_, joinedActiveFloatingTab_, hasFloatingTabs_;

    /* LibreOffice and Plasma need workarounds. */
    bool isLibreoffice_, isPlasma_;
    /* So far, only VirtualBox has introduced itself as "Qt-subapplication" and
       doesn't accept compositing. */
    bool subApp_;
    /* Some apps shouldn't have translucent windows. */
    bool isOpaque_;

    /* Hacks */
    bool isDolphin_;
    bool isPcmanfm_;

    bool isKrita_; // Because of bugs in Krita 5.1.0

    bool isKvM_; // To handle translucency in Kvantum Manager on changing the theme

    /* The size of the slider handle with no tick mark (if it exists) */
    mutable int ticklessSliderHandleSize_;

    /* For identifying KisSliderSpinBox */
    bool isKisSlider_;

    /* Keep track of the sunken button (used instead of a private header for menu positioning). */
    //mutable KvPointer<QWidget> sunkenButton_;
    mutable QPointer<QWidget> sunkenButton_;

    /* For not getting the menu/tooltip shadows repeatedly.
       They're used to find blurred regions and also to position menus correctly. */
    QList<qreal> menuShadow_;
    QList<int> realMenuShadow_;
    QList<qreal> tooltipShadow_;
    /* Whether the menu shadow is rendered by Kvantum (-> getShadow), so that
       the outlines are drawn without consulting the composite spec again. */
    bool renderedMenuShadow_;
    /* Whether the compositor draws the rendered menu shadow outside the menu
       ("menu_shadow_compositor"; Wayland, with KDE Frameworks), so that no
       space is reserved for it and menus aren't moved because of it. */
    bool compositorMenuShadow_;
    /* Whether a menu item is being drawn into its fade layer
       (-> drawFadedMenuItem), so that it is drawn there as usual. */
    mutable bool inMenuFadeLayer_;
    /* Whether the panel of a line edit in a menu is being drawn, before its
       placeholder is drawn over it (-> PE_PanelLineEdit). */
    mutable bool inMenuLineEditPanel_;
    /* the fades of scrolled menus as they ease in and out (-> menuFadeStrengths) */
    struct MenuFadeAnim {
      QPointer<QWidget> menu;
      qreal up = 0, down = 0;             // how far they have come in
      qreal upTarget = 0, downTarget = 0;
    };
    mutable QHash<const QWidget*, MenuFadeAnim> menuFadeAnims_;
    /* the wheel deltas a menu has received towards its next scroll step
       (-> eventFilter, QEvent::Wheel) */
    QHash<const QObject*, int> menuWheelDeltas_;
    mutable QTimer *menuFadeTimer_;
    mutable QElapsedTimer menuFadeClock_;

    /* This will be useful if we want to disable compositing under some DEs. */
    bool noComposite_;
    /* For correct updating on mouseover with active tab overlapping */
    QRect tabHoverRect_;

    /* For enforcing the text color of inactive selected items. */
    bool hasInactiveSelItemCol_;
    /* Does the toggled (active but unfocused) view-item have a high contrast with the pressed one? */
    bool toggledItemHasContrast_;

    /* The standard palette (for not setting it frequently): */
    mutable QPalette standardPalette_;

    /* List of menus drawn by Kvantum and their margins
       (for preventing redundant computations): */
    mutable QHash<const QWidget*, QList<int>> drawnMenus_;

    // For not searching the SVG file too often:
    mutable QHash<const QString, bool>expandedBorders_;
    mutable QHash<const QString, bool>flatArrows_;
    mutable QHash<const QString, bool>elements_;

    mutable QHash<const QObject*, Animation*> animations_; // For transient scrollbars

    // For item views:
    mutable QStyleOptionViewItem *cachedOption_;
    mutable QRect decorationRect_, displayRect_, checkRect_;
};
}

#endif

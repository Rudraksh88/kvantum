/*
 * Copyright (C) Pedram Pourang (aka Tsu Jan) 2014-2026 <tsujan2000@gmail.com>
 *
 * Kvantum is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Kvantum is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef MENUSHADOWHELPER_H
#define MENUSHADOWHELPER_H

#include <QObject>
#include <QHash>
#include <QPixmap>
#include <functional>

class QWidget;
class KWindowShadow;

namespace Kvantum {

/* Hands the rendered shadow of a menu to the compositor, which draws it
   outside the menu (KWindowShadow: org_kde_kwin_shadow under Wayland), instead
   of the menu drawing it into a margin of its own surface. A Wayland client
   can't tell the compositor that a part of its popup is only a shadow, so
   that margin counted as a part of the menu wherever the menu was placed:
   menus stayed that far from the screen edges and their positions had to be
   corrected by it. Here, nothing is reserved, and the shadow may be as deep
   and as soft as the theme wants without moving a menu.

   KWin takes a pixel of a tile for a logical pixel and scales the tiles with
   the output, whatever the device pixel ratio of their images is, and the
   padding is logical too. So, the tiles are made at a ratio of 1. They are
   the tiles that the shadow is otherwise drawn with (-> Style::menuShadowTiles),
   with the menu cut out of them: they reach inside the menu by its corner
   radius and the reach of the blur, so that they fill the corners that the
   rounding leaves, and KWin draws that part behind the menu. */
class MenuShadowHelper : public QObject
{
  Q_OBJECT

  public:
    /* Makes the tiles of the shadow of a menu of the given (logical) size,
       at a pixel ratio of 1, and gives the size of their corners. */
    using TileMaker = std::function<QPixmap(const QSize &menuSize, int *cornerSize)>;

    /* "extent" is how far the shadow reaches outside the menu, and
       "clearance" the margin that the menu reserves inside its surface, which
       the shadow is drawn under (-> Style::menuShadowReserve). */
    MenuShadowHelper (QObject *parent, int extent, int clearance, TileMaker tiles);
    ~MenuShadowHelper() override;

    void registerWidget (QWidget *widget);
    void unregisterWidget (QWidget *widget);

    bool eventFilter (QObject *o, QEvent *e) override;

  private:
    /* (Re)creates the shadow of a shown widget: its platform surface is made
       anew whenever it is shown (and destroyed when it is hidden). */
    void install (QWidget *widget);
    void uninstall (QWidget *widget);

    struct Shadow {
      KWindowShadow *shadow = nullptr;
      qint64 tilesKey = 0; // the tiles it was made with
    };

    int extent_;
    int clearance_;
    TileMaker tiles_;
    QHash<const QObject*, Shadow> shadows_;
};

}

#endif

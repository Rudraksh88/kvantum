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

#include "menushadowhelper.h"

#include <QEvent>
#include <QImage>
#include <QWidget>
#include <QWindow>

#include <KWindowShadow>
#include <KWindowShadowTile>

#include <utility>

namespace Kvantum {

MenuShadowHelper::MenuShadowHelper (QObject *parent, int extent, int clearance,
                                    TileMaker tiles)
    : QObject (parent),
      extent_ (qMax(0, extent)),
      clearance_ (qBound(0, clearance, qMax(0, extent))),
      tiles_ (std::move(tiles))
{
}

MenuShadowHelper::~MenuShadowHelper()
{
  for (const Shadow &s : std::as_const(shadows_))
    delete s.shadow;
}

void MenuShadowHelper::registerWidget (QWidget *widget)
{
  if (widget == nullptr || shadows_.contains(widget))
    return;
  shadows_.insert(widget, Shadow());
  widget->installEventFilter(this);
  connect(widget, &QObject::destroyed, this, [this](QObject *o) {
    const Shadow s = shadows_.take(o);
    delete s.shadow;
  });
  if (widget->isVisible())
    install(widget);
}

void MenuShadowHelper::unregisterWidget (QWidget *widget)
{
  if (widget == nullptr || !shadows_.contains(widget))
    return;
  widget->removeEventFilter(this);
  disconnect(widget, &QObject::destroyed, this, nullptr);
  const Shadow s = shadows_.take(widget);
  delete s.shadow;
}

bool MenuShadowHelper::eventFilter (QObject *o, QEvent *e)
{
  QWidget *widget = qobject_cast<QWidget*>(o);
  if (widget == nullptr)
    return false;
  switch (e->type())
  {
    case QEvent::Show:
      install(widget);
      break;
    case QEvent::Hide:
      uninstall(widget);
      break;
    case QEvent::Resize:
      /* the tiles of a menu that is too short (or narrow) for two corners
         are made for its size (-> Style::menuShadowTiles) */
      if (widget->isVisible())
        install(widget);
      break;
    default:
      break;
  }
  return false;
}

/* The tile image is split as drawShadowTiles() splits it: along an axis that
   has room for two corners, into the two corners and the stretchable middle;
   otherwise, into the halves next to its two ends, the middle tile being a
   single pixel that KWin stretches over nothing. */
static void splitAxis (int len, int corner, int &first, int &mid, int &last)
{
  if (len > 2*corner)
  {
    first = last = corner;
    mid = len - 2*corner;
  }
  else
  {
    first = len/2;
    last = len - first;
    mid = 0;
  }
}

static KWindowShadowTile::Ptr makeTile (const QImage &image, const QRect &r)
{
  KWindowShadowTile::Ptr tile = KWindowShadowTile::Ptr::create();
  /* a middle tile without room gets a pixel, since a tile can't be empty */
  QRect rect = r;
  if (rect.width() <= 0) rect.setWidth(1);
  if (rect.height() <= 0) rect.setHeight(1);
  tile->setImage(image.copy(rect.intersected(image.rect())));
  return tile;
}

void MenuShadowHelper::install (QWidget *widget)
{
  auto it = shadows_.find(widget);
  if (it == shadows_.end())
    return;
  /* a detached menu (Surfboard's pointed root) draws a shadow of its own */
  QWindow *window = widget->windowHandle();
  if (window == nullptr || widget->testAttribute(Qt::WA_X11NetWmWindowTypeMenu))
  {
    uninstall(widget);
    return;
  }

  /* the menu itself, inside the clearance it reserves */
  const QSize menuSize = widget->size().shrunkBy(QMargins(clearance_, clearance_,
                                                          clearance_, clearance_));
  if (menuSize.isEmpty())
  {
    uninstall(widget);
    return;
  }
  int corner = 0;
  const QPixmap tiles = tiles_(menuSize, &corner);
  if (tiles.isNull() || corner <= 0)
  {
    uninstall(widget);
    return;
  }

  Shadow &s = it.value();
  if (s.shadow != nullptr && s.shadow->isCreated() && s.tilesKey == tiles.cacheKey()
      && s.shadow->window() == window)
  {
    return;
  }
  if (s.shadow == nullptr)
    s.shadow = new KWindowShadow(this);
  else
    s.shadow->destroy();
  s.tilesKey = tiles.cacheKey();

  const QImage image = tiles.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
  const int w = image.width();
  const int h = image.height();
  int xf, xm, xl, yf, ym, yl;
  splitAxis(w, corner, xf, xm, xl);
  splitAxis(h, corner, yf, ym, yl);
  const int xr = w - xl; // where the last column starts
  const int yb = h - yl; // where the last row starts

  s.shadow->setTopLeftTile(makeTile(image, QRect(0, 0, xf, yf)));
  s.shadow->setTopTile(makeTile(image, QRect(qMin(xf, w - 1), 0, xm, yf)));
  s.shadow->setTopRightTile(makeTile(image, QRect(xr, 0, xl, yf)));
  s.shadow->setRightTile(makeTile(image, QRect(xr, qMin(yf, h - 1), xl, ym)));
  s.shadow->setBottomRightTile(makeTile(image, QRect(xr, yb, xl, yl)));
  s.shadow->setBottomTile(makeTile(image, QRect(qMin(xf, w - 1), yb, xm, yl)));
  s.shadow->setBottomLeftTile(makeTile(image, QRect(0, yb, xf, yl)));
  s.shadow->setLeftTile(makeTile(image, QRect(0, qMin(yf, h - 1), xf, ym)));
  /* The tiles reach outside the menu by the extent of the shadow, and the
     menu is inside its clearance; so, they reach outside the window by the
     difference, their part over the clearance being drawn behind it. */
  const int pad = extent_ - clearance_;
  s.shadow->setPadding(QMargins(pad, pad, pad, pad));
  s.shadow->setWindow(window);
  s.shadow->create();
}

void MenuShadowHelper::uninstall (QWidget *widget)
{
  auto it = shadows_.find(widget);
  if (it == shadows_.end() || it.value().shadow == nullptr)
    return;
  it.value().shadow->destroy();
  it.value().tilesKey = 0;
}

}

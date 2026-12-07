/*
 * Copyright (C) Pedram Pourang (aka Tsu Jan) 2014-2024 <tsujan2000@gmail.com>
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

#include "Kvantum.h"

#include <QSvgRenderer>
#include <QPixmapCache>
#include <QPainter>
#include <QPainterPath>
#include <QApplication>
#include <QImage>
#include <QtMath>
#include <QMenu>
#include <QComboBox>
#include <QAbstractItemView>
#include <QWidgetAction>
#include <QLineEdit>
#include <QToolButton>
#include <QActionGroup>
#include <QTimer>
#include <QElapsedTimer>
#include <cmath>

#include <vector>

namespace Kvantum
{

/* A single moving-average pass over "count" lines of "len" pixels each,
   "step" being the distance between the pixels of a line and "lineStep"
   that between the lines. Out-of-range pixels are clamped to the edges,
   which is harmless here because the image is padded with transparency. */
static void boxBlurPass(const quint8 *src, quint8 *dst,
                        int len, int count, int r,
                        int step, int lineStep)
{
  const int d = 2*r + 1;
  for (int i = 0; i < count; ++i)
  {
    const quint8 *s = src + i*lineStep;
    quint8 *t = dst + i*lineStep;
    int sum = 0;
    for (int j = -r; j <= r; ++j)
      sum += s[qBound(0, j, len-1)*step];
    for (int j = 0; j < len; ++j)
    {
      t[j*step] = static_cast<quint8>(sum/d);
      sum += s[qBound(0, j+r+1, len-1)*step] - s[qBound(0, j-r, len-1)*step];
    }
  }
}

/* Blurs the alpha channel of a premultiplied ARGB image, dropping its colors.
   Three box passes are a good approximation of a Gaussian blur. Each pass
   spreads the image by the box radius, which is chosen such that the total
   spread never exceeds "radius" — otherwise, the shadow could be cut by the
   space that is reserved for it. */
static void blurAlpha(QImage &img, int radius)
{
  const int w = img.width();
  const int h = img.height();
  if (radius < 1 || w < 1 || h < 1) return;

  int r = radius/3;
  int passes = 3;
  if (r == 0)
  { // a single pass, with the whole radius, for very small shadows
    r = radius;
    passes = 1;
  }

  std::vector<quint8> a(static_cast<size_t>(w)*static_cast<size_t>(h));
  std::vector<quint8> b(a.size());
  for (int y = 0; y < h; ++y)
  {
    const QRgb *line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
    quint8 *dst = a.data() + static_cast<size_t>(y)*static_cast<size_t>(w);
    for (int x = 0; x < w; ++x)
      dst[x] = static_cast<quint8>(qAlpha(line[x]));
  }

  for (int i = 0; i < passes; ++i)
  {
    boxBlurPass(a.data(), b.data(), w, h, r, 1, w); // horizontally
    boxBlurPass(b.data(), a.data(), h, w, r, w, 1); // vertically
  }

  for (int y = 0; y < h; ++y)
  {
    QRgb *line = reinterpret_cast<QRgb*>(img.scanLine(y));
    const quint8 *src = a.data() + static_cast<size_t>(y)*static_cast<size_t>(w);
    for (int x = 0; x < w; ++x)
      line[x] = qRgba(0, 0, 0, src[x]); // a valid premultiplied pixel
  }
}

/* Turns a rendered shape into an opaque silhouette by scaling its alpha channel
   up to the maximum alpha it contains (and drops its colors). Without this, the
   shadow of a translucent menu would be seen through the menu itself. Returns
   false if the shape is completely transparent. */
static bool solidifyAlpha(QImage &img)
{
  const int w = img.width();
  const int h = img.height();
  if (w < 1 || h < 1) return false;

  int maxAlpha = 0;
  for (int y = 0; y < h && maxAlpha < 255; ++y)
  {
    const QRgb *line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
    for (int x = 0; x < w; ++x)
      maxAlpha = qMax(maxAlpha, qAlpha(line[x]));
  }
  if (maxAlpha == 0) return false;

  for (int y = 0; y < h; ++y)
  {
    QRgb *line = reinterpret_cast<QRgb*>(img.scanLine(y));
    for (int x = 0; x < w; ++x)
    {
      line[x] = qRgba(0, 0, 0, // a valid premultiplied pixel
                      qMin(255, qAlpha(line[x])*255/maxAlpha));
    }
  }
  return true;
}

/* The superellipse exponent of a squircle corner whose midpoint is that of a
   cubic corner with handles of "k" times its radius ("menu_squircle_k"). The
   midpoint of the cubic is at (4 + 3k)/8 of the radius along each axis, and
   that of |x|^n + |y|^n = 1 at 2^(-1/n). This is the mapping by which the dock
   hands its own k to the blur effect, so that the effect's superellipse mask
   meets a menu that is drawn with the same k. A circle is k = 0.5523, n = 2. */
static inline qreal squircleExponent(qreal k)
{
  const qreal mid = (static_cast<qreal>(4) + static_cast<qreal>(3)*k)/static_cast<qreal>(8);
  if (mid <= static_cast<qreal>(0.7072)) return static_cast<qreal>(2);
  return qMin(static_cast<qreal>(8), -std::log(static_cast<qreal>(2))/std::log(mid));
}

/* The shape of the menu: a rectangle whose corners are circles of "radius", or
   superellipses of exponent "n" (> 2), as the blur effect masks them. */
static QPainterPath menuCornerPath(const QRectF &bounds, qreal radius, qreal n)
{
  QPainterPath path;
  radius = qMin(radius, qMin(bounds.width(), bounds.height())/static_cast<qreal>(2));
  if (radius <= static_cast<qreal>(0))
  {
    path.addRect(bounds);
    return path;
  }
  if (n <= static_cast<qreal>(2.0001))
  {
    path.addRoundedRect(bounds, radius, radius);
    return path;
  }
  /* Each corner is traced from its own center, with x = r cos^(2/n) t and
     y = r sin^(2/n) t. The steps are fine enough for the chords to stay well
     within a hundredth of a pixel from the curve, even at the largest radius
     and scale factor. */
  const int steps = 48;
  const qreal e = static_cast<qreal>(2)/n;
  auto corner = [&path, radius, e, steps](qreal cx, qreal cy, qreal sx, qreal sy, bool down) {
    for (int i = 0; i <= steps; ++i)
    {
      const qreal t = static_cast<qreal>(down ? steps - i : i)/static_cast<qreal>(steps)
                      * static_cast<qreal>(M_PI_2);
      const QPointF pt(cx + sx*radius*std::pow(std::cos(t), e),
                       cy + sy*radius*std::pow(std::sin(t), e));
      if (path.elementCount() == 0) path.moveTo(pt);
      else path.lineTo(pt);
    }
  };
  const qreal l = bounds.left() + radius, r = bounds.right() - radius;
  const qreal t = bounds.top() + radius, b = bounds.bottom() - radius;
  corner(r, t, 1, -1, true); // from the top edge down to the right one
  corner(r, b, 1, 1, false);
  corner(l, b, -1, 1, true);
  corner(l, t, -1, -1, false);
  path.closeSubpath();
  return path;
}

/* A rectangle whose corners are traced as menuCornerPath() traces them, but
   with a horizontal radius "rx" and vertical radii "ryTop" and "ryBottom" of
   their own: a highlight that keeps the centers of the corners of its menu
   (-> drawMenuHighlight) has radii that differ by axis wherever the space
   beside it differs, and between its top and bottom if the two insets of the
   menu do. The radii are limited to half the rectangle, and a corner with a
   radius of zero is square. */
static QPainterPath menuHighlightPath(const QRectF &bounds, qreal rx,
                                      qreal ryTop, qreal ryBottom, qreal n)
{
  QPainterPath path;
  const qreal zero = static_cast<qreal>(0);
  const qreal two = static_cast<qreal>(2);
  rx = qBound(zero, rx, bounds.width()/two);
  ryTop = qBound(zero, ryTop, bounds.height()/two);
  ryBottom = qBound(zero, ryBottom, bounds.height()/two);
  if (rx <= zero || (ryTop <= zero && ryBottom <= zero))
  {
    path.addRect(bounds);
    return path;
  }
  if (n <= static_cast<qreal>(2.0001) && ryTop == ryBottom)
  {
    path.addRoundedRect(bounds, rx, ryTop);
    return path;
  }
  /* as in menuCornerPath(), with x = rx cos^(2/n) t and y = ry sin^(2/n) t */
  const int steps = 48;
  const qreal e = two/qMax(n, static_cast<qreal>(1));
  auto corner = [&path, e, steps, zero](qreal cx, qreal cy, qreal sx, qreal sy,
                                        qreal cornerRx, qreal cornerRy, bool down) {
    if (cornerRx <= zero || cornerRy <= zero)
    { // a square corner
      const QPointF pt(cx + sx*cornerRx, cy + sy*cornerRy);
      if (path.elementCount() == 0) path.moveTo(pt);
      else path.lineTo(pt);
      return;
    }
    for (int i = 0; i <= steps; ++i)
    {
      const qreal t = static_cast<qreal>(down ? steps - i : i)/static_cast<qreal>(steps)
                      * static_cast<qreal>(M_PI_2);
      const QPointF pt(cx + sx*cornerRx*std::pow(std::cos(t), e),
                       cy + sy*cornerRy*std::pow(std::sin(t), e));
      if (path.elementCount() == 0) path.moveTo(pt);
      else path.lineTo(pt);
    }
  };
  const qreal l = bounds.left() + rx, r = bounds.right() - rx;
  const qreal t = bounds.top() + ryTop, b = bounds.bottom() - ryBottom;
  corner(r, t, 1, -1, rx, ryTop, true); // from the top edge down to the right one
  corner(r, b, 1, 1, rx, ryBottom, false);
  corner(l, b, -1, 1, rx, ryBottom, true);
  corner(l, t, -1, -1, rx, ryTop, false);
  path.closeSubpath();
  return path;
}

/* Cuts the corners of what is drawn inside "bounds", so that the menu gets the
   corner radius that its theme declares with "menu_radius" and the shape that
   "menu_squircle_k" gives them. Everything is in device pixels and the painter
   should be able to clear pixels. */
static void cutMenuCorners(QPainter *painter, const QRectF &bounds, qreal radius, qreal n)
{
  if (radius <= static_cast<qreal>(0) || !bounds.isValid()) return;
  QPainterPath corners;
  corners.addRect(bounds);
  const QPainterPath rounded = menuCornerPath(bounds, radius, n);
  painter->save();
  painter->setRenderHint(QPainter::Antialiasing, true);
  painter->setCompositionMode(QPainter::CompositionMode_Clear);
  painter->fillPath(corners.subtracted(rounded), Qt::black);
  painter->restore();
}

/* Shrinks ("dilate" being false) or grows the silhouette of an alpha mask by
   "w" pixels, with a minimum or maximum filter over a disc. Since "w" is small
   and the tiles are tiny, a naive window is used. */
static void morphAlpha(QImage &img, int w, bool dilate)
{
  const int wd = img.width();
  const int h = img.height();
  if (w < 1 || wd < 1 || h < 1) return;

  std::vector<quint8> a(static_cast<size_t>(wd)*static_cast<size_t>(h));
  std::vector<quint8> b(a.size());
  for (int y = 0; y < h; ++y)
  {
    const QRgb *line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
    quint8 *dst = a.data() + static_cast<size_t>(y)*static_cast<size_t>(wd);
    for (int x = 0; x < wd; ++x)
      dst[x] = static_cast<quint8>(qAlpha(line[x]));
  }

  /* NOTE: The window is a disc and not a square, although a square one could be
           separated into two cheap passes. Only a disc turns a rounded corner
           into a concentric one, whose radius differs by exactly "w". With a
           square, the corner would be moved by up to w*sqrt(2) diagonally and
           the outlines made from it wouldn't be concentric. */
  QList<QPoint> disc;
  for (int dy = -w; dy <= w; ++dy)
  {
    for (int dx = -w; dx <= w; ++dx)
    {
      if (dx*dx + dy*dy <= w*w)
        disc.append(QPoint(dx, dy));
    }
  }

  for (int y = 0; y < h; ++y)
  {
    for (int x = 0; x < wd; ++x)
    {
      int m = dilate ? 0 : 255;
      for (const QPoint &d : std::as_const(disc))
      {
        const int v = a[static_cast<size_t>(qBound(0, y + d.y(), h-1))
                        *static_cast<size_t>(wd)
                        + static_cast<size_t>(qBound(0, x + d.x(), wd-1))];
        m = dilate ? qMax(m, v) : qMin(m, v);
        if (m == (dilate ? 255 : 0)) break;
      }
      b[static_cast<size_t>(y)*static_cast<size_t>(wd) + static_cast<size_t>(x)]
        = static_cast<quint8>(m);
    }
  }
  a.swap(b);

  for (int y = 0; y < h; ++y)
  {
    QRgb *line = reinterpret_cast<QRgb*>(img.scanLine(y));
    const quint8 *src = a.data() + static_cast<size_t>(y)*static_cast<size_t>(wd);
    for (int x = 0; x < wd; ++x)
      line[x] = qRgba(0, 0, 0, src[x]); // a valid premultiplied pixel
  }
}

/* The widths of the two menu outlines, in whole device pixels. An outline is
   never thinner than one device pixel. */
static void outlineWidths(qreal w1, qreal w2, qreal pixelRatio, int &e1, int &e2)
{
  w1 = qBound(static_cast<qreal>(0), w1, static_cast<qreal>(8));
  w2 = qBound(static_cast<qreal>(0), w2, static_cast<qreal>(8));
  e1 = w1 > static_cast<qreal>(0) ? qMax(1, qRound(w1*pixelRatio)) : 0;
  e2 = w2 > static_cast<qreal>(0) ? qMax(1, qRound(w2*pixelRatio)) : 0;
}

/* Subtracts the alpha of "inner" from that of "img", so that what remains is
   the band between the two silhouettes. */
static void subtractAlpha(QImage &img, const QImage &inner)
{
  const int w = img.width();
  const int h = img.height();
  if (inner.width() != w || inner.height() != h) return;
  for (int y = 0; y < h; ++y)
  {
    QRgb *line = reinterpret_cast<QRgb*>(img.scanLine(y));
    const QRgb *iLine = reinterpret_cast<const QRgb*>(inner.constScanLine(y));
    for (int x = 0; x < w; ++x)
      line[x] = qRgba(0, 0, 0, qMax(0, qAlpha(line[x]) - qAlpha(iLine[x])));
  }
}

/* Draws the 9 tiles of "tiles" into "bounds", stretching the middle ones.
   The center is skipped because something is always drawn over it.

   Along an axis where the bounds can't hold two corner tiles -- a menu with a
   single item is shorter than that -- the two corner tiles meet halfway and
   each is cut there, keeping the part next to its own end. They aren't
   squeezed into the bounds: that would stretch them, and with them the
   shadow and the rounded corners of the menu that is cut out of it, which
   would then fall inside the menu. Tiles that are as long as the bounds along
   that axis (-> menuShadowTiles, menuOutlineTiles) are thus drawn as they are.

   NOTE: The geometry is computed in device pixels and the targets are given as
         real rectangles. Otherwise, with a fractional scale factor, the corner
         tiles would be resampled -- their size in device pixels isn't the
         logical size times the scale factor -- and they would also land on
         fractions of device pixels, which would blur the outlines and leave
         seams between the tiles. */
static void drawShadowTiles(QPainter *painter, const QRect &devBounds,
                            const QPixmap &tiles, int sd, qreal pixelRatio)
{
  const int l = devBounds.left();
  const int t = devBounds.top();
  const int w = devBounds.width();
  const int h = devBounds.height();
  const int tw = tiles.width();
  const int th = tiles.height();
  if (w <= 0 || h <= 0 || tw <= 0 || th <= 0 || sd <= 0) return;

  /* how an axis of the bounds is split into the part of the first corner tile,
     the stretched middle and the part of the last corner tile */
  struct Span {
    int first; int mid; int last;
    int srcMid; // the stretchable length of the tiles
  };
  auto split = [sd](int len, int tileLen, Span &s) -> bool
  {
    if (len >= 2*sd && tileLen > 2*sd)
    {
      s = {sd, len - 2*sd, sd, tileLen - 2*sd};
      return true;
    }
    if (len <= tileLen)
    { // the corner tiles meet halfway
      s = {len/2, 0, len - len/2, 0};
      return true;
    }
    return false;
  };
  Span X, Y;
  if (!split(w, tw, X) || !split(h, th, Y))
  { // tiles too small for the bounds (shouldn't happen)
    painter->drawPixmap(QRectF(static_cast<qreal>(l)/pixelRatio,
                               static_cast<qreal>(t)/pixelRatio,
                               static_cast<qreal>(w)/pixelRatio,
                               static_cast<qreal>(h)/pixelRatio),
                        tiles, QRectF(tiles.rect()));
    return;
  }

  auto blit = [painter, &tiles, pixelRatio](int x, int y, int w, int h,
                                            const QRect &source)
  {
    if (w <= 0 || h <= 0 || source.isEmpty()) return;
    painter->drawPixmap(QRectF(static_cast<qreal>(x)/pixelRatio,
                               static_cast<qreal>(y)/pixelRatio,
                               static_cast<qreal>(w)/pixelRatio,
                               static_cast<qreal>(h)/pixelRatio),
                        tiles, QRectF(source));
  };

  const int r = l + X.first + X.mid; // where the last column starts
  const int b = t + Y.first + Y.mid; // where the last row starts
  // corners
  blit(l,t,X.first,Y.first, QRect(0,0,X.first,Y.first));
  blit(r,t,X.last,Y.first, QRect(tw-X.last,0,X.last,Y.first));
  blit(l,b,X.first,Y.last, QRect(0,th-Y.last,X.first,Y.last));
  blit(r,b,X.last,Y.last, QRect(tw-X.last,th-Y.last,X.last,Y.last));
  // edges
  if (X.mid > 0)
  {
    blit(l+X.first,t,X.mid,Y.first, QRect(sd,0,X.srcMid,Y.first));
    blit(l+X.first,b,X.mid,Y.last, QRect(sd,th-Y.last,X.srcMid,Y.last));
  }
  if (Y.mid > 0)
  {
    blit(l,t+Y.first,X.first,Y.mid, QRect(0,sd,X.first,Y.srcMid));
    blit(r,t+Y.first,X.last,Y.mid, QRect(tw-X.last,sd,X.last,Y.srcMid));
  }
}

/* Here, instead of using the render() method of QSvgRenderer
   directly, we first make a QPixmap for drawing SVG elements. */
static inline void drawSvgElement(QSvgRenderer *renderer, QPainter *painter,
                                  const QRect &bounds, const QString &element,
                                  qreal pixelRatio)
{
  QPixmap pixmap = QPixmap((QSizeF(bounds.size())*pixelRatio).toSize());
  pixmap.fill(QColor(Qt::transparent));
  QPainter p;
  p.begin(&pixmap);
  renderer->render(&p,element);
  p.end();
  painter->drawPixmap(bounds,pixmap,pixmap.rect());
}

bool Style::renderElement(QPainter *painter,
                          const QString &element,
                          const QRect &bounds,
                          int hsize, int vsize, // pattern sizes
                          bool usePixmap // first make a QPixmap for drawing
                         ) const
{
  if (element.isEmpty() || !bounds.isValid() || painter->opacity() == 0)
    return true;

  QSvgRenderer *renderer = nullptr;
  QString _element(element);

  if (themeRndr_ && themeRndr_->isValid()
      && (themeRndr_->elementExists(_element)
          || themeRndr_->elementExists(_element.remove(KL1("-inactive")))
          // fall back to the normal state if other states aren't found
          || themeRndr_->elementExists(_element.replace(KL1("-toggled"),KL1("-normal"))
                                               .replace(KL1("-pressed"),KL1("-normal"))
                                               .replace(KL1("-focused"),KL1("-normal")))))
  {
    renderer = themeRndr_;
  }
  /* always use the default SVG image (which doesn't contain
     any object for the inactive state) as fallback */
  else if (defaultRndr_ && defaultRndr_->isValid())
  {
    _element = element;
    if (defaultRndr_->elementExists(_element.remove(KL1("-inactive")))
        // even the default theme may not have all states
        || defaultRndr_->elementExists(_element.replace(KL1("-toggled"),KL1("-normal"))
                                               .replace(KL1("-pressed"),KL1("-normal"))
                                               .replace(KL1("-focused"),KL1("-normal"))))
    {
      renderer = defaultRndr_;
    }
  }
  if (!renderer) return false;

  qreal pixelRatio = painter->device() ? painter->device()->devicePixelRatioF()
                                       : qApp->devicePixelRatio();
  pixelRatio = qMax(pixelRatio, static_cast<qreal>(1));
  if (static_cast<qreal>(qRound(pixelRatio)) != pixelRatio)
  { // in this special case, we prevent one-pixel gaps between rectangles as far as possible
    painter->save();
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    usePixmap = true;
  }

  if (hsize < 0) // means no tiling pattern (for windows/dialogs)
  {
    if (renderer->elementExists(_element+"-pattern"))
    {
      if (usePixmap)
        drawSvgElement(renderer,painter,bounds,_element,pixelRatio);
      else
        renderer->render(painter,_element,bounds);
    }
    else if (hsize == -2) // translucency without overlay pattern
    {
      QColor wc = standardPalette().color(QPalette::Window);
      wc.setAlpha(240);
      painter->fillRect(bounds, wc);
    }
  }
  else if (hsize > 0 || vsize > 0)
  {
    /* draw the pattern over the background
       if a separate pattern element exists */
    if (renderer->elementExists(_element+"-pattern"))
    {
      if (usePixmap)
        drawSvgElement(renderer,painter,bounds,_element,pixelRatio);
      else
        renderer->render(painter,_element,bounds);
      _element = _element+"-pattern";
    }

    int width = hsize > 0 ? hsize : bounds.width();
    int height = vsize > 0 ? vsize : bounds.height();
    QString str = QString("%1-%2-%3").arg(_element)
                                     .arg(QString().setNum(width))
                                     .arg(QString().setNum(height));
    QPixmap pixmap;
    if (!QPixmapCache::find(str, &pixmap))
    {
      pixmap = QPixmap(width, height);
      pixmap.fill(QColor(Qt::transparent));
      QPainter p;
      p.begin(&pixmap);
      renderer->render(&p,_element);
      p.end();
      QPixmapCache::insert(str, pixmap);
    }
    painter->drawTiledPixmap(bounds,pixmap);
  }
  else
  {
    if (usePixmap)
      drawSvgElement(renderer,painter,bounds,_element,pixelRatio);
    else
      renderer->render(painter,_element,bounds);
  }

  if (static_cast<qreal>(qRound(pixelRatio)) != pixelRatio)
    painter->restore();

  return true;
}

/* The number of stretchable pixels at the middle of the shadow/outline tiles. */
static const int SHADOW_MID = 2;

QImage Style::menuShapeMask(const frame_spec &fspec, const interior_spec &ispec,
                            const QSize &size, const QRect &body, qreal pixelRatio) const
{ // "size" and "body" are in device pixels
  QImage shape(qMax(1, size.width()), qMax(1, size.height()),
               QImage::Format_ARGB32_Premultiplied);
  if (shape.isNull()) return QImage();
  shape.fill(Qt::transparent);

  /* NOTE: The shape is drawn with device pixels -- and not by scaling the
           painter -- so that its edges always fall on whole pixels. Otherwise,
           with a fractional scale factor, the silhouette would be antialiased
           and the outlines made from it would be blurred and blended together. */
  frame_spec dspec = fspec;
  dspec.left = qRound(static_cast<qreal>(fspec.left)*pixelRatio);
  dspec.right = qRound(static_cast<qreal>(fspec.right)*pixelRatio);
  dspec.top = qRound(static_cast<qreal>(fspec.top)*pixelRatio);
  dspec.bottom = qRound(static_cast<qreal>(fspec.bottom)*pixelRatio);
  {
    QPainter p(&shape);
    if (getFromRGBA(tspec_.menu_background_color).isValid())
    { // the menu is a plain rectangle, drawn by Kvantum
      p.fillRect(body, Qt::black); // only the alpha matters
    }
    else
    {
      if (!renderInterior(&p, body, dspec, ispec, ispec.element+"-normal"))
        p.fillRect(interiorRect(body,dspec), Qt::black);
      renderFrame(&p, body, dspec, dspec.element+"-normal");
    }
  }
  if (!solidifyAlpha(shape)) return QImage(); // nothing is drawn
  /* The theme may want a corner radius of its own, which the SVG element can't
     give. Then, the whole shape is rounded here -- and so are the shadow and
     the outlines, which are made from it. */
  if (tspec_.menu_radius > static_cast<qreal>(0))
  {
    QPainter p(&shape);
    cutMenuCorners(&p, QRectF(body), tspec_.menu_radius*pixelRatio,
                   squircleExponent(tspec_.menu_squircle_k));
  }
  return shape;
}

QPixmap Style::menuShadowTiles(const frame_spec &fspec, const interior_spec &ispec,
                               int depth, qreal pixelRatio, int *cornerSize,
                               const QSize &menuSize) const
{
  const theme_spec tspec_now = settings_->getCompositeSpec();
  const int radius = qBound(0, tspec_now.menu_shadow_radius, depth);
  if (radius == 0) return QPixmap();

  /* the shadow shouldn't fall outside the space reserved for it */
  const int maxOffset = depth - radius;
  const int xOff = qBound(-maxOffset, tspec_now.menu_shadow_x_offset, maxOffset);
  const int yOff = qBound(-maxOffset, tspec_now.menu_shadow_y_offset, maxOffset);

  QColor col = getFromRGBA(tspec_now.menu_shadow_color);
  if (!col.isValid())
    col = QColor(0, 0, 0, 128);

  /* NOTE: The geometry is in device pixels, so that the tiles are drawn without
           being resampled and always meet the menu exactly, whatever the scale
           factor is. */
  const int f = qMax(qMax(fspec.left,fspec.right), qMax(fspec.top,fspec.bottom));
  /* the corners of the menu are shaped by its frame and by its corner radius */
  const int fDev = qRound(qMax(static_cast<qreal>(f), tspec_.menu_radius)*pixelRatio);
  const int depthDev = qRound(static_cast<qreal>(depth)*pixelRatio);
  int radiusDev = qMax(1, qRound(static_cast<qreal>(radius)*pixelRatio));
  const int xOffDev = qRound(static_cast<qreal>(xOff)*pixelRatio);
  const int yOffDev = qRound(static_cast<qreal>(yOff)*pixelRatio);
  const int midDev = qMax(2, qRound(static_cast<qreal>(SHADOW_MID)*pixelRatio));
  /* The corners of the frame affect the shadow up to "radius" pixels away from
     them. So, the tiles are cut beyond that; otherwise, the stretched middle
     tiles wouldn't match the corner ones. */

  const int c = fDev + radiusDev;
  const int side = c + depthDev; // the corner tiles are this wide
  if (cornerSize) *cornerSize = side;

  /* Along an axis where the menu is too short for two corner tiles -- as a
     menu with a single item often is -- the shape is as long as the menu, and
     so are the tiles. There, the two corners are close enough to shade the
     same part of the shadow, which the corner tiles of a longer menu, cut
     where they meet (-> drawShadowTiles), wouldn't show; and the corner radius
     may be limited to half the menu (-> menuCornerPath). */
  const int bw = menuSize.width() > 0 && menuSize.width() < 2*c
                 ? menuSize.width() : 2*c + midDev;
  const int bh = menuSize.height() > 0 && menuSize.height() < 2*c
                 ? menuSize.height() : 2*c + midDev;

  /* NOTE: The address of this style object is a part of the key because
           QPixmapCache is shared by the whole app but a style object is
           made anew for each theme. */
  const QString key = QString("kv_menu_shadow-%1-%2-%3-%4-%5-%6-%7-%8-%9-%10-%11x%12")
                      .arg(reinterpret_cast<quintptr>(this))
                      .arg(fspec.element).arg(ispec.element)
                      .arg(fDev).arg(depthDev).arg(radiusDev)
                      .arg(xOffDev).arg(yOffDev)
                      .arg(col.rgba()).arg(pixelRatio)
                      .arg(bw).arg(bh);
  QPixmap pixmap;
  if (QPixmapCache::find(key, &pixmap))
    return pixmap;

  /* the shape whose shadow is to be cast */
  const QRect body(depthDev, depthDev, bw, bh);
  const QImage shape = menuShapeMask(fspec, ispec,
                                     QSize(bw + 2*depthDev, bh + 2*depthDev),
                                     body, pixelRatio);
  if (shape.isNull()) return QPixmap();

  QImage img(shape.size(), QImage::Format_ARGB32_Premultiplied);
  if (img.isNull()) return QPixmap();
  img.fill(Qt::transparent);
  {
    QPainter p(&img);
    p.drawImage(QPoint(xOffDev, yOffDev), shape);
  }

  blurAlpha(img, radiusDev);

  {
    QPainter p(&img);
    /* give the blurred shape its color... */
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(img.rect(), col);
    /* ... and cut the menu out of it, so that a translucent
       menu isn't darkened by its own shadow */
    p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    p.drawImage(QPoint(0,0), shape);
  }

  pixmap = QPixmap::fromImage(img);
  QPixmapCache::insert(key, pixmap);
  return pixmap;
}

QPixmap Style::menuOutlineTiles(const frame_spec &fspec, const interior_spec &ispec,
                                qreal pixelRatio,
                                int *cornerSize, int *padding,
                                const QSize &menuSize) const
{
  const qreal w1 = qBound(static_cast<qreal>(0), tspec_.menu_outline_width, static_cast<qreal>(8));
  const qreal w2 = qBound(static_cast<qreal>(0), tspec_.menu_inner_outline_width, static_cast<qreal>(8));
  if (w1 + w2 <= static_cast<qreal>(0)) return QPixmap();

  /* a glass menu has its light where the inner outline would be */
  const bool glass = tspec_.menu_glass;
  if (glass && w1 <= static_cast<qreal>(0)) return QPixmap();

  QColor col1 = getFromRGBA(tspec_.menu_outline_color);
  QColor col2 = getFromRGBA(tspec_.menu_inner_outline_color);
  if (!col1.isValid()) col1 = QColor(0, 0, 0, 96);
  if (!col2.isValid()) col2 = QColor(255, 255, 255, 40);

  /* The widths are rounded to whole device pixels -- an outline can't be
     thinner than one of them -- and the opacity is reduced by as much as the
     rounding widened the outline. That way, a fractional width gives a real
     hairline whenever the scale factor allows it. */
  int e1 = 0, e2 = 0;
  outlineWidths(w1, glass ? static_cast<qreal>(0) : w2, pixelRatio, e1, e2);
  if (e1 > 0)
    col1.setAlphaF(col1.alphaF() * qMin(static_cast<qreal>(1),
                                        w1*pixelRatio/static_cast<qreal>(e1)));
  if (e2 > 0)
    col2.setAlphaF(col2.alphaF() * qMin(static_cast<qreal>(1),
                                        w2*pixelRatio/static_cast<qreal>(e2)));

  const int f = qMax(qMax(fspec.left,fspec.right), qMax(fspec.top,fspec.bottom));
  /* as with the shadow tiles, the corner radius shapes the corners too */
  const int fDev = qRound(qMax(static_cast<qreal>(f), tspec_.menu_radius)*pixelRatio);
  const int midDev = qMax(2, qRound(static_cast<qreal>(SHADOW_MID)*pixelRatio));
  /* The mask is padded, so that the shape doesn't touch the image edges;
     otherwise, eroding it would keep the outermost pixels and dilating it would
     be cut. */
  const int reach = e1 + e2;
  const int pad = 1;
  /* As with the shadow tiles, the corners are cut beyond the distance at which
     they can still affect the result -- here, the reach of the erosion, which
     is two-dimensional and would otherwise smear the rounded corners into the
     stretched middle tiles. */
  const int c = fDev + reach;
  const int side = c + pad;
  if (cornerSize) *cornerSize = side;
  if (padding) *padding = pad;

  /* as with the shadow tiles, a menu too short (or too narrow) for two corner
     tiles has its shape made as long as itself along that axis */
  const int bw = menuSize.width() > 0 && menuSize.width() < 2*c
                 ? menuSize.width() : 2*c + midDev;
  const int bh = menuSize.height() > 0 && menuSize.height() < 2*c
                 ? menuSize.height() : 2*c + midDev;

  /* With glass, the dark ring is fainter along the top and bottom than at the
     sides, as the dock draws it: its opacity goes from that of its color at
     the left and right borders to "center strength" times it, over a distance
     of "corner reach" times the corner radius (plus the width of the ring).
     That is measured in pixels from each side, so that the stretched middle of
     the tiles is at the center strength and the tiles stay valid. */
  const qreal centerStrength = glass ? tspec_.menu_glass_outer_center_strength
                                     : static_cast<qreal>(1);
  const qreal ramp = glass
                     ? qBound(static_cast<qreal>(1),
                              (tspec_.menu_radius*tspec_.menu_glass_outer_corner_reach + w1)
                                * pixelRatio,
                              static_cast<qreal>(c))
                     : static_cast<qreal>(1);

  const QString key = QString("kv_menu_outline-%1-%2-%3-%4-%5-%6-%7-%8-%9-%10-%11x%12")
                      .arg(reinterpret_cast<quintptr>(this))
                      .arg(fspec.element).arg(ispec.element).arg(fDev)
                      .arg(e1).arg(e2)
                      .arg(col1.rgba()).arg(col2.rgba()).arg(pixelRatio)
                      .arg(glass ? QString("g%1:%2").arg(centerStrength).arg(ramp)
                                 : QString("d"))
                      .arg(bw).arg(bh);
  QPixmap pixmap;
  if (QPixmapCache::find(key, &pixmap))
    return pixmap;

  const QRect body(pad, pad, bw, bh);
  const QImage shape = menuShapeMask(fspec, ispec, QSize(bw + 2*pad, bh + 2*pad),
                                     body, pixelRatio);
  if (shape.isNull()) return QPixmap();

  /* the outlines are the bands between the shape and its eroded copies */
  QImage img(shape.size(), QImage::Format_ARGB32_Premultiplied);
  if (img.isNull()) return QPixmap();
  img.fill(Qt::transparent);

  /* Both outlines are drawn inside the shape, the outer one being its outermost
     ring, so that they belong to the menu and are the same with and without a
     shadow, which is cast around them. Whatever covers them -- a menu item that
     is spread across the whole width -- gets them drawn over it again
     (-> drawMenuOutlineOverItem). */
  QImage inner = shape; // the boundary between the two outlines
  const QImage &outer = shape; // the outer boundary of the outer outline
  if (e1 > 0)
    morphAlpha(inner, e1, false);

  QImage innermost = inner; // the inner boundary of the inner outline
  if (e2 > 0)
    morphAlpha(innermost, e2, false);

  QPainter p(&img);
  if (e1 > 0)
  {
    QImage band = outer;
    subtractAlpha(band, inner);
    QPainter bp(&band);
    bp.setCompositionMode(QPainter::CompositionMode_SourceIn);
    bp.fillRect(band.rect(), col1);
    bp.end();
    if (centerStrength < static_cast<qreal>(1))
    { // the side emphasis of the glass (see above)
      const qreal bodyW = static_cast<qreal>(body.width());
      for (int x = 0; x < band.width(); ++x)
      {
        const qreal from = static_cast<qreal>(x - pad) + static_cast<qreal>(0.5);
        const qreal edge = qMin(from, bodyW - from);
        const qreal f = static_cast<qreal>(1)
                        - (static_cast<qreal>(1) - centerStrength)
                          * qBound(static_cast<qreal>(0), edge/ramp, static_cast<qreal>(1));
        const int m = qRound(f*static_cast<qreal>(256));
        if (m >= 256) continue;
        for (int y = 0; y < band.height(); ++y)
        {
          QRgb &px = reinterpret_cast<QRgb*>(band.scanLine(y))[x];
          if (px == 0) continue;
          px = qRgba((qRed(px)*m) >> 8, (qGreen(px)*m) >> 8,
                     (qBlue(px)*m) >> 8, (qAlpha(px)*m) >> 8);
        }
      }
    }
    p.drawImage(QPoint(0,0), band);
  }
  if (e2 > 0)
  {
    QImage band = inner;
    subtractAlpha(band, innermost);
    QPainter bp(&band);
    bp.setCompositionMode(QPainter::CompositionMode_SourceIn);
    bp.fillRect(band.rect(), col2);
    bp.end();
    p.drawImage(QPoint(0,0), band);
  }
  p.end();

  pixmap = QPixmap::fromImage(img);
  QPixmapCache::insert(key, pixmap);
  return pixmap;
}

/* The glass of a menu (-> "menu_outline_style=glass") is a port of the glass of
   Surfboard's Grid panel (its "bell rim", stacks/native/tooltippaint.cpp in
   the dock), so that a value that is tuned there can be copied here.

   The dock builds its light from contour bands -- the outline of the panel,
   inset by one more pixel each time and stroked one and a half pixels wide --
   whose strengths follow a profile across the depth of the light. Here, the
   same light is worked out for each device pixel from its distance to the
   border, which is exact for the rounded rectangle of the menu at any scale
   factor and needs no stroking: the profile is averaged over the pixel,
   which is what antialiasing the bands does, and multiplied by the overlap of
   the dock's bands (each band is half a pixel wider than the step between
   two of them, so that a point is lit by 1.5 of them on average).

   Then, as the dock does it:
     - the rim falls off linearly, the glow exponentially;
     - the rim is whole along the top and bottom, its corner arcs included,
       and along the sides it goes from "side rim" beside the corners to
       "side rim middle" at mid-height (the dock fades it out completely);
     - the glow is only at the top and the bottom, fading out downwards and
       upwards over its own depth, the corner radius and the dark ring;
     - everything is multiplied by a bell across the width, whose ends are at
       "bell ends" of its middle;
     - a faint glow would show contour bands as integers, so the light is
       dithered, with a noise that only depends on the place of the pixel in
       the menu, so that a part of the menu that is drawn again matches it. */
namespace {

struct GlassLight {
  qreal ratio; // device pixels per logical pixel
  qreal w, h; // the menu, in device pixels
  qreal radius; // its corner radius, in device pixels
  qreal exponent; // of its corners (-> menuCornerPath)
  qreal innerEdge; // where the light begins, in device pixels
  qreal glowDepth, glowGain, glowFalloff; // depths in logical pixels
  qreal rimDepth, rimGain;
  qreal glowFade, rimFade; // shares of the height
  qreal sideRim, sideMiddle, sideCurve;
  qreal bellEnds;
  qreal r, g, b; // the color of the light, its alpha included
};

/* The integral of a profile from the border to "u" (a share of its depth). */
inline qreal linearIntegral(qreal u)
{
  u = qBound(static_cast<qreal>(0), u, static_cast<qreal>(1));
  return u - u*u/static_cast<qreal>(2);
}
/* exp(-k u), shifted and rescaled to go from 1 to 0 without a kink */
inline qreal falloffIntegral(qreal u, qreal k)
{
  u = qBound(static_cast<qreal>(0), u, static_cast<qreal>(1));
  if (k < static_cast<qreal>(1e-4)) return linearIntegral(u);
  const qreal end = std::exp(-k);
  return ((static_cast<qreal>(1) - std::exp(-k*u))/k - u*end)
         / (static_cast<qreal>(1) - end);
}

/* The average of a profile over the part of a pixel that is between "s0" and
   "s1" (logical pixels past the inner edge), the pixel being "len" wide. */
template <typename F>
inline qreal profileAverage(qreal s0, qreal s1, qreal len, qreal depth, F integral)
{
  if (depth <= static_cast<qreal>(0) || s1 <= static_cast<qreal>(0) || s0 >= depth)
    return static_cast<qreal>(0);
  return depth*(integral(s1/depth) - integral(s0/depth))/len;
}

/* how much of the contour bands overlap (see above) */
inline qreal bandOverlap(qreal depth)
{
  if (depth <= static_cast<qreal>(0)) return static_cast<qreal>(0);
  const qreal step = depth/std::ceil(depth);
  return (step + static_cast<qreal>(0.5))/step;
}

/* The dock's fade at the top and bottom: 1 at either edge, 0 from "fade" in. */
inline qreal edgeFade(qreal t, qreal fade)
{
  if (t <= static_cast<qreal>(0) || t >= static_cast<qreal>(1)) return static_cast<qreal>(1);
  if (fade <= static_cast<qreal>(1e-9)) return static_cast<qreal>(0);
  if (t < fade) return static_cast<qreal>(1) - t/fade;
  if (t > static_cast<qreal>(1) - fade) return (t - (static_cast<qreal>(1) - fade))/fade;
  return static_cast<qreal>(0);
}

/* The distance of a point inside a rounded rectangle at (0,0) to its border,
   negative outside it. The corners are circles, or superellipses of exponent
   "n" (> 2), whose distance is the dock's and the blur effect's
   (|x|^n + |y|^n)^(1/n) - r divided by the length of its gradient: exact on
   the curve, where the rim is, and close enough deeper in for the glow. */
inline qreal insideDistance(qreal x, qreal y, qreal w, qreal h, qreal r, qreal n)
{
  const qreal qx = qAbs(x - w/static_cast<qreal>(2)) - (w/static_cast<qreal>(2) - r);
  const qreal qy = qAbs(y - h/static_cast<qreal>(2)) - (h/static_cast<qreal>(2) - r);
  if (n > static_cast<qreal>(2.0001) && qx > static_cast<qreal>(0) && qy > static_cast<qreal>(0))
  {
    const qreal norm = std::pow(std::pow(qx, n) + std::pow(qy, n), static_cast<qreal>(1)/n);
    if (norm > static_cast<qreal>(1e-6))
    {
      const qreal g = std::hypot(std::pow(qx/norm, n - static_cast<qreal>(1)),
                                 std::pow(qy/norm, n - static_cast<qreal>(1)));
      return (r - norm)/qMax(g, static_cast<qreal>(1e-6));
    }
  }
  const qreal outside = std::hypot(qMax(qx, static_cast<qreal>(0)),
                                   qMax(qy, static_cast<qreal>(0)));
  return r - outside - qMin(qMax(qx, qy), static_cast<qreal>(0));
}

/* triangular dither in (-1, 1) code values, fixed for each pixel of the menu */
inline quint32 mixBits(quint32 v)
{
  v ^= v >> 16; v *= 0x7feb352du; v ^= v >> 15; v *= 0x846ca68bu; v ^= v >> 16;
  return v;
}
inline qreal dither(int x, int y)
{
  const quint32 hash = mixBits(static_cast<quint32>(x)*0x9e3779b1u
                               ^ mixBits(static_cast<quint32>(y) + 0x85ebca77u));
  return static_cast<qreal>(hash & 0xffffu)/static_cast<qreal>(65536)
         + static_cast<qreal>(hash >> 16)/static_cast<qreal>(65536)
         - static_cast<qreal>(1);
}

/* Adds the light to the color channels of "img", whose pixel (0,0) is at
   "origin" in the menu, without changing its alpha (it is the dock's
   plus-lighter). Pixels that are transparent are skipped when "onSurface" is
   true, so that no light is left outside the menu; otherwise, "img" is a layer
   whose alpha is zero and that is added to what is under it. */
void addGlassLight(QImage &img, const QPoint &origin, const GlassLight &L,
                   bool withGlow, bool onSurface)
{
  const bool glowOn = withGlow && L.glowGain > static_cast<qreal>(0)
                      && L.glowDepth > static_cast<qreal>(0);
  const bool rimOn = L.rimGain > static_cast<qreal>(0) && L.rimDepth > static_cast<qreal>(0);
  if (!glowOn && !rimOn) return;
  const qreal len = static_cast<qreal>(1)/L.ratio; // a pixel, in logical pixels
  const qreal half = static_cast<qreal>(0.5);
  const qreal glowReach = L.innerEdge + (glowOn ? L.glowDepth*L.ratio : 0) + 1;
  const qreal rimReach = L.innerEdge + (rimOn ? L.rimDepth*L.ratio : 0) + 1;

  /* the bell, for each column */
  std::vector<qreal> across(static_cast<size_t>(img.width()));
  for (int x = 0; x < img.width(); ++x)
  {
    const qreal u = qBound(static_cast<qreal>(0),
                           (static_cast<qreal>(origin.x() + x) + half)/L.w,
                           static_cast<qreal>(1));
    across[static_cast<size_t>(x)] = (static_cast<qreal>(1) + L.bellEnds)/static_cast<qreal>(2)
                                     + (static_cast<qreal>(1) - L.bellEnds)/static_cast<qreal>(2)
                                       * std::cos(static_cast<qreal>(2)*M_PI*(u - half));
  }

  for (int y = 0; y < img.height(); ++y)
  {
    const int my = origin.y() + y; // the row in the menu
    const qreal py = static_cast<qreal>(my) + half;
    const qreal t = py/L.h;
    const qreal glowRow = glowOn ? edgeFade(t, L.glowFade) : static_cast<qreal>(0);
    qreal rimRow = static_cast<qreal>(0);
    if (rimOn)
    {
      const qreal side = L.sideMiddle
                         + (L.sideRim - L.sideMiddle)
                           * std::pow(qAbs(static_cast<qreal>(2)*qBound(static_cast<qreal>(0), t,
                                                                         static_cast<qreal>(1))
                                           - static_cast<qreal>(1)),
                                      L.sideCurve);
      rimRow = qMax(edgeFade(t, L.rimFade), side);
    }
    if (glowRow <= static_cast<qreal>(0) && rimRow <= static_cast<qreal>(0)) continue;

    /* Away from the top and the bottom, only the columns near the sides can be
       lit -- with their corner arcs, which curve in by up to the radius. */
    const qreal reach = glowRow > static_cast<qreal>(0) ? qMax(glowReach, rimReach) : rimReach;
    const qreal fromEdge = qMin(py, L.h - py);
    int firstGap = img.width(), lastGap = img.width(); // columns to skip
    if (fromEdge > reach)
    {
      firstGap = qMax(0, static_cast<int>(std::ceil(reach + L.radius)) - origin.x());
      lastGap = qMin(img.width(),
                     static_cast<int>(std::floor(L.w - reach - L.radius)) - origin.x());
    }

    QRgb *line = reinterpret_cast<QRgb*>(img.scanLine(y));
    for (int x = 0; x < img.width(); ++x)
    {
      if (x >= firstGap && x < lastGap)
      {
        x = lastGap - 1;
        continue;
      }
      const QRgb p = line[x];
      if (onSurface && qAlpha(p) == 0) continue;
      const int mx = origin.x() + x;
      const qreal d = insideDistance(static_cast<qreal>(mx) + half, py, L.w, L.h,
                                     L.radius, L.exponent);
      const qreal s = (d - L.innerEdge)/L.ratio; // logical pixels past the inner edge
      const qreal s0 = s - len/static_cast<qreal>(2);
      const qreal s1 = s + len/static_cast<qreal>(2);
      if (s1 <= static_cast<qreal>(0)) continue;
      qreal value = static_cast<qreal>(0);
      if (rimRow > static_cast<qreal>(0))
        value += rimRow*L.rimGain*profileAverage(s0, s1, len, L.rimDepth, linearIntegral);
      if (glowRow > static_cast<qreal>(0))
      {
        const qreal k = L.glowFalloff;
        value += glowRow*L.glowGain
                 *profileAverage(s0, s1, len, L.glowDepth,
                                 [k](qreal u) { return falloffIntegral(u, k); });
      }
      if (value <= static_cast<qreal>(0)) continue;
      value *= across[static_cast<size_t>(x)]*static_cast<qreal>(255);
      const qreal n = dither(mx, my) + half;
      const int addR = static_cast<int>(std::floor(value*L.r + n));
      const int addG = static_cast<int>(std::floor(value*L.g + n));
      const int addB = static_cast<int>(std::floor(value*L.b + n));
      if (addR <= 0 && addG <= 0 && addB <= 0) continue;
      line[x] = qRgba(qMin(qRed(p) + qMax(addR, 0), 255),
                      qMin(qGreen(p) + qMax(addG, 0), 255),
                      qMin(qBlue(p) + qMax(addB, 0), 255),
                      qAlpha(p));
    }
  }
}

}

bool Style::hasMenuOutlines() const
{
  return tspec_.menu_outline_width
         + (tspec_.menu_glass ? static_cast<qreal>(0) : tspec_.menu_inner_outline_width)
         > static_cast<qreal>(0);
}

void Style::addMenuGlassLight(QImage &img, const QPoint &origin, const QSize &menuDev,
                              qreal pixelRatio, bool onSurface) const
{
  if (!tspec_.menu_glass || img.isNull() || menuDev.isEmpty()) return;
  if (img.format() != QImage::Format_ARGB32_Premultiplied) return;

  QColor col = getFromRGBA(tspec_.menu_glass_color);
  if (!col.isValid()) col = QColor(Qt::white);

  GlassLight L;
  L.ratio = pixelRatio;
  L.w = static_cast<qreal>(menuDev.width());
  L.h = static_cast<qreal>(menuDev.height());
  /* the corners are cut as cutMenuCorners() cuts them */
  L.radius = qMin(tspec_.menu_radius*pixelRatio, qMin(L.w, L.h)/static_cast<qreal>(2));
  L.exponent = squircleExponent(tspec_.menu_squircle_k);
  /* the light begins where the dark ring ends */
  int e1 = 0, e2 = 0;
  outlineWidths(tspec_.menu_outline_width, 0, pixelRatio, e1, e2);
  L.innerEdge = static_cast<qreal>(e1);
  L.glowDepth = tspec_.menu_glass_glow_depth;
  L.glowGain = tspec_.menu_glass_glow_light*bandOverlap(L.glowDepth);
  L.glowFalloff = tspec_.menu_glass_glow_falloff;
  L.rimDepth = tspec_.menu_glass_rim_depth;
  L.rimGain = tspec_.menu_glass_rim_light*bandOverlap(L.rimDepth);
  /* As in the dock, the light fades out from the top and the bottom over its
     depth, the dark ring and half the radius -- the radius that is asked for,
     so that a short menu fades as a tall one does. */
  auto fade = [&L, this](qreal depth) {
    return qBound(static_cast<qreal>(0),
                  (L.innerEdge + tspec_.menu_radius*L.ratio/static_cast<qreal>(2) + depth*L.ratio)
                    / L.h,
                  static_cast<qreal>(0.5));
  };
  L.glowFade = fade(L.glowDepth);
  L.rimFade = fade(L.rimDepth);
  L.sideRim = tspec_.menu_glass_side_rim;
  L.sideMiddle = tspec_.menu_glass_side_rim_middle;
  L.sideCurve = tspec_.menu_glass_side_rim_curve;
  L.bellEnds = tspec_.menu_glass_bell_ends;
  L.r = col.redF()*col.alphaF();
  L.g = col.greenF()*col.alphaF();
  L.b = col.blueF()*col.alphaF();

  /* over an item, only the rim is drawn again (-> drawMenuOutlineOverItem) */
  addGlassLight(img, origin, L, onSurface, onSurface);
}

QPixmap Style::menuPanelPixmap(const frame_spec &fspec, const interior_spec &ispec,
                               const QSize &dev, qreal pixelRatio) const
{ // "dev" is in device pixels
  if (dev.isEmpty()) return QPixmap();

  const QString key = QString("kv_menu_panel-%1-%2-%3-%4-%5-%6-%7-%8-%9")
                      .arg(reinterpret_cast<quintptr>(this))
                      .arg(fspec.element).arg(ispec.element)
                      .arg(dev.width()).arg(dev.height()).arg(pixelRatio)
                      /* the frame widths may be those of the menu margins */
                      .arg(fspec.left + fspec.right).arg(fspec.top + fspec.bottom)
                      .arg(tspec_.menu_glass ? 1 : 0);
  QPixmap pixmap;
  if (QPixmapCache::find(key, &pixmap))
    return pixmap;

  /* The frame is drawn with device pixels, so that its parts always meet at
     whole pixels. With a fractional scale factor, drawing it in logical
     coordinates would leave a partially transparent seam between the frame
     and the interior. */
  frame_spec dspec = fspec;
  dspec.left = qRound(static_cast<qreal>(fspec.left)*pixelRatio);
  dspec.right = qRound(static_cast<qreal>(fspec.right)*pixelRatio);
  dspec.top = qRound(static_cast<qreal>(fspec.top)*pixelRatio);
  dspec.bottom = qRound(static_cast<qreal>(fspec.bottom)*pixelRatio);

  /* an image, whose pixels the light of a glass menu is added to */
  QImage img(dev, QImage::Format_ARGB32_Premultiplied); // its pixel ratio is 1
  if (img.isNull()) return QPixmap();
  img.fill(Qt::transparent);
  const QRect r(QPoint(0,0), dev);
  {
    QPainter p(&img);
    const QColor bgCol = getFromRGBA(tspec_.menu_background_color);
    if (bgCol.isValid())
    { /* The theme gives a plain background, which is drawn here instead of the
         SVG element. Then, nothing has to follow the corners of that element,
         which can't be rounded like the menu. */
      p.fillRect(r, bgCol);
    }
    else
    {
      if (!renderInterior(&p, r, dspec, ispec, ispec.element+"-normal"))
        p.fillRect(interiorRect(r,dspec), standardPalette().color(QPalette::Window));
      renderFrame(&p, r, dspec, dspec.element+"-normal");
    }
    /* the corner radius of the theme, as with the silhouette */
    cutMenuCorners(&p, QRectF(r), tspec_.menu_radius*pixelRatio,
                   squircleExponent(tspec_.menu_squircle_k));
  }
  /* The light of the glass belongs to the surface: it is under the items and
     their highlights, as it is under the contents of the dock's panel. */
  addMenuGlassLight(img, QPoint(0,0), dev, pixelRatio, true);
  pixmap = QPixmap::fromImage(img);
  if (pixmap.isNull()) return QPixmap();

  if (dev.width()*dev.height() <= 4000000) // don't evict everything else
    QPixmapCache::insert(key, pixmap);
  return pixmap;
}

/* Snaps a real number to whole device pixels. */
static inline qreal snapToDevice(qreal v, qreal pixelRatio)
{
  return static_cast<qreal>(qRound(v*pixelRatio))/pixelRatio;
}

/* A rectangle in whole device pixels, with its far corner rounded instead of
   its size. The size on its own may be rounded in the other direction, in which
   case the far border lands a device pixel away from where the same rounding
   would put it if it were reached as a coordinate -- and then a border and
   whatever is measured from it disagree by that pixel. */
static inline QRect deviceRect(const QRect &r, qreal pixelRatio)
{
  const int l = qRound(static_cast<qreal>(r.left())*pixelRatio);
  const int t = qRound(static_cast<qreal>(r.top())*pixelRatio);
  const int rt = qRound(static_cast<qreal>(r.left() + r.width())*pixelRatio);
  const int b = qRound(static_cast<qreal>(r.top() + r.height())*pixelRatio);
  return QRect(l, t, rt - l, b - t);
}

/* Whether a space that was measured is the one the theme asks for, so that the
   edge beside it is at an end of the menu and not between two items. */
static inline bool isEndSpace(qreal measured, qreal asked)
{
  return qAbs(measured - asked) < static_cast<qreal>(0.5);
}

/* Qt cuts the items of a scrolled menu where its scroll arrows begin
   (-> QMenu::paintEvent, which clips each item to its rectangle minus the
   rows of the arrows), and the cut stays a hard edge however the item is
   drawn. With "menu_scroll_fade", an item that is within that distance of a
   shown arrow is drawn into a layer instead, and the layer is drawn under the
   arrow's row and the margin beyond it too, as content sliding to the edge
   of the menu: its alpha fades from nothing at that edge, through the margin
   and the row, to full that distance past the row, so that no band is left
   where the items stop short of the edge. The arrows aren't drawn then
   (-> CE_MenuScroller). Only the item fades --
   its text, icons and highlight -- while the panel under it, which is drawn
   before the items, stays as it is.

   The fade is full wherever something is hidden past the edge, but it comes
   in and goes out over a moment (-> menuFadeStrengths) instead of at once,
   when a menu starts being scrolled and when it reaches an end. Qt scrolls by
   whole items, and the items are drawn where Qt puts them: drawing them
   elsewhere, to make the steps glide, was tried and dropped, because Qt
   still finds the item under the mouse where it put it, and so selected an
   item that wasn't the one drawn there and scrolled to it.

   Qt scrolls a menu by moving the rectangles of its items
   (-> QMenuPrivate::scrollMenu), which actionGeometry() gives: how far the
   first item is above the top of the item area is how far the menu is
   scrolled, and how far the last one is below its bottom how much is left.
   The arrows are where Qt puts them: PM_MenuScrollerHeight high, inside the
   panel width and the vertical margin of the menu (measured with Qt 6.12:
   the items are cut 16 + 16 px from the top of a menu whose margin and
   scroller height are both 16). */
bool Style::drawFadedMenuItem(const QStyleOption *option, QPainter *painter,
                              const QWidget *widget) const
{
  const int fade = tspec_.menu_scroll_fade;
  if (fade <= 0 || inMenuFadeLayer_ || option == nullptr || painter == nullptr)
    return false;
  const QMenu *menu = qobject_cast<const QMenu*>(widget);
  const QRect r = option->rect;
  if (menu == nullptr || !r.isValid() || widget->testAttribute(Qt::WA_StyleSheetTarget))
    return false;

  /* the visible items, with the places Qt has given them */
  QList<QPair<QAction*, QRect>> items;
  const QList<QAction*> actions = menu->actions();
  for (QAction *a : actions)
  {
    if (!a->isVisible()) continue;
    const QRect g = menu->actionGeometry(a);
    if (g.isValid()) items.append(qMakePair(a, g));
  }
  if (items.isEmpty()) return false;
  const QRect first = items.first().second;
  const QRect last = items.last().second;

  const int fw = pixelMetric(PM_MenuPanelWidth, nullptr, menu);
  const int vm = pixelMetric(PM_MenuVMargin, nullptr, menu);
  const int scroller = pixelMetric(PM_MenuScrollerHeight, nullptr, menu);
  const QMargins cm = menu->contentsMargins();
  /* the outer edges of the arrows' rows and the inner ones, where Qt cuts
     the items */
  const qreal upOuter = static_cast<qreal>(fw + vm + cm.top());
  const qreal downOuter = static_cast<qreal>(menu->height() - fw - vm - cm.bottom());
  const qreal upEdge = upOuter + static_cast<qreal>(scroller);
  const qreal downEdge = downOuter - static_cast<qreal>(scroller);
  const qreal f = static_cast<qreal>(fade);
  const qreal zero = static_cast<qreal>(0);
  const qreal one = static_cast<qreal>(1);
  /* the edges of the menu itself, inside what it reserves for its shadow */
  QRect panel;
  if (!menuPanelRect(widget, panel)) panel = menu->rect();
  const qreal bodyTop = static_cast<qreal>(panel.top());
  const qreal bodyBottom = static_cast<qreal>(panel.top() + panel.height());

  /* whether something is hidden past each end, and how far the fade there
     has come in or gone out */
  const bool hiddenUp = first.top() < fw + vm + cm.top();
  const bool hiddenDown = last.top() + last.height() > menu->height() - fw - vm - cm.bottom();
  qreal upAmount = zero, downAmount = zero;
  menuFadeStrengths(menu, hiddenUp, hiddenDown, upAmount, downAmount);
  if (upAmount <= zero && downAmount <= zero && !hiddenUp && !hiddenDown)
    return false;

  /* An item is drawn here if it reaches into a fade or under the row of a
     shown arrow, where Qt would cut it. */
  const auto reachesUp = [&](const QRect &g) {
    return (hiddenUp || upAmount > zero) && static_cast<qreal>(g.top()) < upEdge + f;
  };
  const auto reachesDown = [&](const QRect &g) {
    return (hiddenDown || downAmount > zero)
           && static_cast<qreal>(g.top() + g.height()) > downEdge - f;
  };
  if (!reachesUp(r) && !reachesDown(r))
    return false; // drawn by Qt as usual

  /* the layers are drawn on device pixels */
  const QTransform toDev = painter->deviceTransform();
  qreal pixelRatio = painter->device() ? painter->device()->devicePixelRatioF()
                                       : qApp->devicePixelRatio();
  pixelRatio = qMax(pixelRatio, one);
  if (toDev.type() > QTransform::TxScale
      || qAbs(toDev.m11() - pixelRatio) > static_cast<qreal>(0.001)
      || qAbs(toDev.m22() - pixelRatio) > static_cast<qreal>(0.001))
  {
    return false;
  }

  const auto smooth = [zero, one](qreal t) {
    t = qBound(zero, t, one);
    return t*t*(static_cast<qreal>(3) - static_cast<qreal>(2)*t);
  };
  const qreal upWeight = smooth(upAmount);
  const qreal downWeight = smooth(downAmount);
  /* Qt's clip leaves the arrows' rows out; an item is drawn under them and
     the margins beyond them as well, but neither past the edges of the menu
     nor outside its own rectangle */
  const QRectF inner(0, bodyTop, menu->width(), bodyBottom - bodyTop);

  /* Draws an item into a layer and the layer, faded, where the item is. The
     fade runs from the edge of the menu to the given distance past the
     arrow's row. The selected item fades only where Qt would hide it, up to
     the inner edge of that row: Qt scrolls the item that the keyboard
     selects until it is partly under the arrow (measured with Qt 6.12),
     where a full fade would take it away, and the mouse may select an item
     there too.

     The layer starts on the device pixel where the item does, so that it is
     drawn back without being resampled, and it has the device pixel ratio of
     the menu, so that whatever measures the ratio while the item is drawn
     into it (the highlight, the vibrant text) does as it would on the menu. */
  const auto paintFaded = [&](const QStyleOption *o) {
    const QRect g = o->rect;
    const QRectF clip = QRectF(g).intersected(inner);
    if (clip.isEmpty()) return;
    const bool nearUp = reachesUp(g);
    const bool nearDown = reachesDown(g);
    const bool selected = o->state & State_Selected;
    const qreal upRamp = qMax(one, (upEdge - bodyTop) + (selected ? zero : f));
    const qreal downRamp = qMax(one, (bodyBottom - downEdge) + (selected ? zero : f));

    const QRectF devF = toDev.mapRect(QRectF(g));
    const int dx0 = qFloor(devF.left());
    const int dy0 = qFloor(devF.top());
    const QSize devSize(qCeil(devF.right()) - dx0, qCeil(devF.bottom()) - dy0);
    if (devSize.isEmpty()) return;
    QImage layer(devSize, QImage::Format_ARGB32_Premultiplied);
    if (layer.isNull()) return;
    layer.setDevicePixelRatio(pixelRatio);
    layer.fill(Qt::transparent);
    const QPointF origin((static_cast<qreal>(dx0) - toDev.dx())/pixelRatio,
                         (static_cast<qreal>(dy0) - toDev.dy())/pixelRatio);
    {
      QPainter lp(&layer);
      lp.setRenderHints(painter->renderHints());
      lp.setFont(painter->font());
      lp.translate(-origin);
      inMenuFadeLayer_ = true;
      drawControl(CE_MenuItem, o, &lp, widget);
      inMenuFadeLayer_ = false;
    }

    /* the fade, row by row, with a smoothstep so that it has no edge where it
       ends, weighed by how far it has come in; the layer is premultiplied, so
       all of a pixel is scaled */
    const int w = layer.width();
    for (int y = 0; y < layer.height(); ++y)
    {
      const qreal ly = (static_cast<qreal>(dy0 + y) + static_cast<qreal>(0.5) - toDev.dy())
                       / pixelRatio;
      qreal k = one;
      if (nearUp)
        k *= one - upWeight*(one - smooth((ly - bodyTop)/upRamp));
      if (nearDown)
        k *= one - downWeight*(one - smooth((bodyBottom - ly)/downRamp));
      if (k >= one) continue;
      const int m = qRound(k*static_cast<qreal>(256));
      QRgb *line = reinterpret_cast<QRgb*>(layer.scanLine(y));
      for (int x = 0; x < w; ++x)
      {
        const QRgb px = line[x];
        if (px == 0) continue;
        line[x] = qRgba((qRed(px)*m) >> 8, (qGreen(px)*m) >> 8,
                        (qBlue(px)*m) >> 8, (qAlpha(px)*m) >> 8);
      }
    }

    painter->save();
    painter->setClipRect(clip);
    painter->drawImage(origin, layer);
    painter->restore();
  };

  paintFaded(option);

  /* Qt doesn't ask for the items that are wholly past the inner edge of an
     arrow's row (measured with Qt 6.12: below the top of the lower row, above
     the bottom of the upper one), although they reach into the margin beyond
     it, which would stay empty. So, the item that Qt asks for last before the
     lower row (first after the upper one) brings them along, made as Qt
     makes the option of an item (-> QMenu::initStyleOption). */
  const QStyleOptionMenuItem *opt = qstyleoption_cast<const QStyleOptionMenuItem*>(option);
  if (opt == nullptr) return true;
  int index = -1;
  for (int i = 0; i < items.size(); ++i)
  {
    if (items.at(i).second == r)
    {
      index = i;
      break;
    }
  }
  if (index < 0) return true;
  const auto paintSkipped = [&](int i) {
    QAction *a = items.at(i).first;
    if (qobject_cast<QWidgetAction*>(a)) return; // drawn by its own widget
    QStyleOptionMenuItem o = *opt;
    o.rect = items.at(i).second;
    o.state = State_None;
    if (a->isEnabled() && menu->isEnabled())
      o.state |= State_Enabled;
    else
      o.palette.setCurrentColorGroup(QPalette::Disabled);
    o.font = a->font().resolve(menu->font());
    o.fontMetrics = QFontMetrics(o.font);
    o.icon = (a->isIconVisibleInMenu()
              && !QApplication::testAttribute(Qt::AA_DontShowIconsInMenus))
             ? a->icon() : QIcon();
    o.checkType = !a->isCheckable()
                  ? QStyleOptionMenuItem::NotCheckable
                  : (a->actionGroup() && a->actionGroup()->isExclusive()
                     ? QStyleOptionMenuItem::Exclusive
                     : QStyleOptionMenuItem::NonExclusive);
    o.checked = a->isChecked();
    if (a->isSeparator())
      o.menuItemType = QStyleOptionMenuItem::Separator;
    else if (a->menu())
      o.menuItemType = QStyleOptionMenuItem::SubMenu;
    else if (a == menu->defaultAction())
      o.menuItemType = QStyleOptionMenuItem::DefaultItem;
    else
      o.menuItemType = QStyleOptionMenuItem::Normal;
    QString text = a->text();
    if (!a->isSeparator() && text.indexOf(QLatin1Char('\t')) == -1)
    {
      const QKeySequence seq = a->shortcut();
      if (!seq.isEmpty())
        text += QLatin1Char('\t') + seq.toString(QKeySequence::NativeText);
    }
    o.text = text;
    paintFaded(&o);
  };
  if (hiddenDown && static_cast<qreal>(r.top()) < downEdge)
  {
    for (int i = index + 1; i < items.size()
                            && static_cast<qreal>(items.at(i).second.top()) < bodyBottom; ++i)
    {
      if (static_cast<qreal>(items.at(i).second.top()) >= downEdge)
        paintSkipped(i);
      else
        break; // Qt asks for it itself
    }
  }
  if (hiddenUp && static_cast<qreal>(r.top() + r.height()) > upEdge)
  {
    for (int i = index - 1; i >= 0
                            && static_cast<qreal>(items.at(i).second.top()
                                                  + items.at(i).second.height()) > bodyTop; --i)
    {
      if (static_cast<qreal>(items.at(i).second.top() + items.at(i).second.height()) <= upEdge)
        paintSkipped(i);
      else
        break; // Qt asks for it itself
    }
  }
  return true;
}

/* How far the fade at each end of a scrolled menu has come in, from 0 to 1:
   it moves towards 1 while something is hidden past that end and towards 0
   otherwise, over 160 ms, so that it comes in when the menu starts being
   scrolled and goes out when it reaches an end. A menu that is shown anew
   starts with its fades as they should be (-> eventFilter, QEvent::Show). */
void Style::menuFadeStrengths(const QWidget *menu, bool up, bool down,
                              qreal &upAmount, qreal &downAmount) const
{
  const qreal zero = static_cast<qreal>(0);
  const qreal one = static_cast<qreal>(1);
  auto it = menuFadeAnims_.find(menu);
  if (it == menuFadeAnims_.end())
  {
    MenuFadeAnim a;
    a.menu = const_cast<QWidget*>(menu);
    a.up = up ? one : zero;
    a.down = down ? one : zero;
    it = menuFadeAnims_.insert(menu, a);
    connect(menu, &QObject::destroyed, this, [this, menu]() {
      menuFadeAnims_.remove(menu);
    });
  }
  MenuFadeAnim &a = it.value();
  a.upTarget = up ? one : zero;
  a.downTarget = down ? one : zero;
  if (a.up != a.upTarget || a.down != a.downTarget)
  {
    if (menuFadeTimer_ == nullptr)
    {
      menuFadeTimer_ = new QTimer(const_cast<Style*>(this));
      menuFadeTimer_->setInterval(16);
      connect(menuFadeTimer_, &QTimer::timeout, this, [this]() { stepMenuFades(); });
    }
    if (!menuFadeTimer_->isActive())
    {
      menuFadeClock_.start();
      menuFadeTimer_->start();
    }
  }
  upAmount = a.up;
  downAmount = a.down;
}

void Style::stepMenuFades() const
{
  const qreal dt = qMin(static_cast<qreal>(0.1),
                        static_cast<qreal>(menuFadeClock_.restart())/static_cast<qreal>(1000));
  const qreal step = dt/static_cast<qreal>(0.16);
  bool moving = false;
  for (auto it = menuFadeAnims_.begin(); it != menuFadeAnims_.end(); ++it)
  {
    MenuFadeAnim &a = it.value();
    if (a.up == a.upTarget && a.down == a.downTarget) continue;
    const auto toward = [step](qreal v, qreal target) {
      return v < target ? qMin(target, v + step) : qMax(target, v - step);
    };
    a.up = toward(a.up, a.upTarget);
    a.down = toward(a.down, a.downTarget);
    if (a.up != a.upTarget || a.down != a.downTarget)
      moving = true;
    if (a.menu)
      a.menu->update();
  }
  if (!moving && menuFadeTimer_)
    menuFadeTimer_->stop();
}

void Style::drawMenuHighlight(QPainter *painter, const QRect &bounds,
                              const QColor &color, const QWidget *widget) const
{
  if (!bounds.isValid() || !color.isValid()) return;

  qreal pixelRatio = painter->device() ? painter->device()->devicePixelRatioF()
                                       : qApp->devicePixelRatio();
  pixelRatio = qMax(pixelRatio, static_cast<qreal>(1));

  /* With spread items, the margins are usually zero and the highlight covers
     the whole width of the menu. Otherwise, they leave a gap around it, as in
     the floating menu items of modern interfaces. The vertical one is half of
     the gap between two highlights, which is how the height of a highlight is
     set apart from the distance between two items (-> "menu_item_vpadding").
     They may be fractional: the edges are snapped to whole device pixels below,
     so half a pixel is a real one wherever the scale factor is 2. */
  QRectF r(bounds);
  r.adjust(tspec_.menu_highlight_hmargin, tspec_.menu_highlight_vmargin,
           -tspec_.menu_highlight_hmargin, -tspec_.menu_highlight_vmargin);
  if (!r.isValid()) return;
  /* Whole device pixels, so that the edges are crisp. NOTE: The right and
     bottom edges of a QRectF that is made from a QRect are already outside it
     -- they aren't its last row and column -- and so, they shouldn't be moved
     by one pixel. Otherwise, the highlight would cover a part of the next item
     and would be cut by the clipping of Qt, which paints each item inside its
     own rectangle (-> QMenu::paintEvent), so that its lower corners would lose
     their rounding, while it would leave a residue in item views, whose
     delegates aren't clipped. */
  QRectF snapped(QPointF(snapToDevice(r.left(), pixelRatio),
                         snapToDevice(r.top(), pixelRatio)),
                 QPointF(snapToDevice(r.right(), pixelRatio),
                         snapToDevice(r.bottom(), pixelRatio)));

  /* An edge that has a border of the menu beside it is put at the distance the
     theme asks for from that border, in whole device pixels, instead of being
     snapped on its own. Snapping the edges is what makes the space at the two
     ends of an axis unequal: it moves them in the same direction, while the two
     spaces are measured in opposite ones, so a space that is the same at both
     ends in logical pixels comes out a device pixel wider at one of them.
     Neither can the space simply be measured and rounded, because the menu is
     stretched onto whole device pixels as well and its two ends aren't the same
     distance from the grid. Only the number the theme names is the same for the
     two of them, and so, only its rounding is. Whatever is left over goes into
     the size of the highlight, where there is nothing beside it to compare it
     with -- unlike the two spaces, which the eye puts side by side, especially
     when a single item floats in a menu of its own. */
  /* the corner radii of a concentric highlight (-> "menu_highlight_concentric"),
     in the units of the painter: the horizontal one and the vertical ones at
     the top and the bottom; negative while not known */
  qreal concentricRx = static_cast<qreal>(-1);
  qreal concentricRyTop = static_cast<qreal>(-1);
  qreal concentricRyBottom = static_cast<qreal>(-1);

  /* A menu that paints its own body names where it is, as a QRect in its
     own coordinates ("_kv_menu_body"): the pointed root menu of Surfboard's
     dock does, whose surface holds its shadow margin and its pointer too, and
     which isn't known here as a menu with a shadow. Otherwise, the highlight
     would be placed and rounded after the whole surface. */
  QRect panel;
  bool panelKnown = false;
  if (qobject_cast<const QMenu*>(widget))
  {
    panel = widget->property("_kv_menu_body").toRect();
    panelKnown = panel.isValid();
  }
  if (!panelKnown)
    panelKnown = menuPanelRect(widget, panel);
  const QTransform toDev = painter->deviceTransform();
  if (toDev.type() <= QTransform::TxScale
      && toDev.m11() > static_cast<qreal>(0) && toDev.m22() > static_cast<qreal>(0)
      && panelKnown)
  {
    /* The device pixel an edge falls on, and the edge that falls on a device
       pixel. The painter is asked where it puts things instead of its scale
       factor being used on its own, because the items of a combo popup are
       drawn on the viewport of its view while its borders belong to the
       container around it, so that the two have different origins. */
    auto devX = [&toDev](qreal x) { return toDev.m11()*x + toDev.dx(); };
    auto devY = [&toDev](qreal y) { return toDev.m22()*y + toDev.dy(); };
    auto ownX = [&toDev](qreal x) { return (x - toDev.dx())/toDev.m11(); };
    auto ownY = [&toDev](qreal y) { return (y - toDev.dy())/toDev.m22(); };

    /* the borders, which are on whole device pixels (-> drawMenuOutline) */
    const int devLeft = qRound(devX(panel.left()));
    const int devTop = qRound(devY(panel.top()));
    const int devRight = qRound(devX(panel.left() + panel.width()));
    const int devBottom = qRound(devY(panel.top() + panel.height()));

    /* The space at the two ends of the menu is its inset plus the margin of the
       highlight. The horizontal one isn't named as a single number -- it also
       has the margin of the menu in it -- but an item is always as far from one
       side of the menu as from the other, so that measuring it on one side is
       enough (and tells a column of a wide menu from a whole item). */
    const qreal vm = tspec_.menu_highlight_vmargin;
    const qreal endTop = static_cast<qreal>(getMenuInset(true)) + vm;
    const qreal endBottom = static_cast<qreal>(getMenuInset(false)) + vm;
    const qreal endLeft = r.left() - static_cast<qreal>(panel.left());
    const qreal endRight = static_cast<qreal>(panel.left() + panel.width()) - r.right();

    /* Qt clips an item to its own rectangle (-> QMenu::paintEvent), so that a
       highlight can't be entered from before the first edge of its item or be
       left after the last one. Those two edges aren't the same distance from
       the borders of the menu in device pixels, because each of them is
       rounded on its own, and one of them may therefore be unable to leave the
       space that is asked for. Whichever end is pushed inwards by that pushes
       the other one as much, so that the two stay equal instead of one of them
       being cut. The two ends of an axis belong to the same item horizontally,
       but to the first and the last item vertically, whose edges are where the
       insets of the menu put them. */
    const int itemLeft = qRound(devX(bounds.left()));
    const int itemRight = qRound(devX(bounds.left() + bounds.width()));
    const int itemTop = qRound(devY(bounds.top()));
    const int itemBottom = qRound(devY(bounds.top() + bounds.height()));
    const int firstTop = qRound(devY(panel.top() + getMenuInset(true)));
    const int lastBottom = qRound(devY(panel.top() + panel.height()
                                       - getMenuInset(false)));
    const int askedH = qRound(endLeft*toDev.m11());
    const int askedTop = qRound(endTop*toDev.m22());
    const int askedBottom = qRound(endBottom*toDev.m22());
    const int pushedH = qMax(0, qMax(itemLeft - devLeft - askedH,
                                     devRight - itemRight - qRound(endRight*toDev.m11())));
    const int pushedV = qMax(0, qMax(firstTop - devTop - askedTop,
                                     devBottom - lastBottom - askedBottom));

    if (tspec_.menu_highlight_concentric)
    {
      /* The corners of the highlight share their centers with those of the
         menu. So, their radius is the one the menu is cut with (-> menuCornerPath)
         minus the space between the two at that end -- the space an end item
         really gets, in device pixels. That space may differ beside the sides
         and above or below, and so may the radii along the two axes. Every
         highlight gets the corners of an end one, so that they are all alike
         and the first and the last nest in the corners of the menu. */
      const qreal R = qMin(tspec_.menu_radius*pixelRatio,
                           static_cast<qreal>(qMin(devRight - devLeft,
                                                   devBottom - devTop))
                             / static_cast<qreal>(2));
      const qreal zero = static_cast<qreal>(0);
      concentricRx = qMax(zero, R - static_cast<qreal>(askedH + pushedH))
                     / toDev.m11();
      concentricRyTop = qMax(zero, R - static_cast<qreal>(askedTop + pushedV))
                        / toDev.m22();
      concentricRyBottom = qMax(zero, R - static_cast<qreal>(askedBottom + pushedV))
                           / toDev.m22();
    }

    if (isEndSpace(endRight, endLeft))
    {
      snapped.setLeft(qMax(ownX(devLeft + askedH + pushedH), ownX(itemLeft)));
      snapped.setRight(qMin(ownX(devRight - askedH - pushedH), ownX(itemRight)));
    }
    if (isEndSpace(r.top() - static_cast<qreal>(panel.top()), endTop))
      snapped.setTop(qMax(ownY(devTop + askedTop + pushedV), ownY(itemTop)));
    if (isEndSpace(static_cast<qreal>(panel.top() + panel.height()) - r.bottom(),
                   endBottom))
    {
      snapped.setBottom(qMin(ownY(devBottom - askedBottom - pushedV), ownY(itemBottom)));
    }
  }
  r = snapped;
  if (!r.isValid()) return;

  if (tspec_.menu_highlight_concentric)
  { // with the superellipse of the menu (-> menuHighlightPath)
    if (concentricRx < static_cast<qreal>(0))
    { // the menu isn't known here; "menu_highlight_radius" is used instead
      concentricRx = concentricRyTop = concentricRyBottom
        = snapToDevice(tspec_.menu_highlight_radius, pixelRatio);
    }
    painter->save();
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->drawPath(menuHighlightPath(r, concentricRx,
                                        concentricRyTop, concentricRyBottom,
                                        squircleExponent(tspec_.menu_squircle_k)));
    painter->restore();
    return;
  }

  const qreal radius = qMin(snapToDevice(tspec_.menu_highlight_radius, pixelRatio),
                            qMin(r.width(), r.height())/static_cast<qreal>(2));
  painter->save();
  painter->setPen(Qt::NoPen);
  painter->setBrush(color);
  if (radius > static_cast<qreal>(0))
  {
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->drawRoundedRect(r, radius, radius);
  }
  else
    painter->fillRect(r, color);
  painter->restore();
}

/* The factor by which a channel of a vibrant text or line is pushed, in the
   premultiplied layer that is added to the surface under it. This is the
   brightness/contrast stage of QtQuick's MultiEffect --
     rgb = (rgb - 0.5a)(1 + contrast) + 0.5a + brightness*a
   with the saturation of the recipe left at zero -- solved for a channel whose
   premultiplied value is c*a, which leaves a factor of the color alone. The
   result is deliberately allowed to pass the alpha: a channel above its own
   alpha adds light to what is under it while hiding almost none of it, which is
   what lets a frosted surface show through the letters. Nothing of that surface
   has to be read, so a blur that only the compositor knows about still tints
   the text. */
static inline qreal vibrancyFactor(qreal c, qreal brightness, qreal contrast)
{
  return (c - static_cast<qreal>(0.5)) * (static_cast<qreal>(1) + contrast)
         + static_cast<qreal>(0.5) + brightness;
}

/* Turns the coverage that was drawn into the layer -- its alpha, at this point,
   is how much of each pixel the glyphs or the line cover -- into the vibrant
   pixel, in place. "opacity" is what that coverage is worth at the end: the
   configured alpha, scaled by the alpha of the color itself.

   The light is worked out from the unrounded coverage rather than from the
   alpha that is stored beside it. That matters more than it looks: the stored
   alpha is a very small integer (8 for an opaque color, at the default), and
   the factor below multiplies it by more than ten, so rounding it first would
   magnify half a unit of it into fourteen units of brightness -- two colors an
   alpha apart came out at 13 and 27, with everything between them collapsed
   onto one or the other. */
static void pushChannels(QImage &layer, const QColor &color, qreal opacity,
                         qreal brightness, qreal contrast)
{
  const qreal fr = vibrancyFactor(color.redF(), brightness, contrast);
  const qreal fg = vibrancyFactor(color.greenF(), brightness, contrast);
  const qreal fb = vibrancyFactor(color.blueF(), brightness, contrast);
  for (int y = 0; y < layer.height(); ++y)
  {
    QRgb *line = reinterpret_cast<QRgb*>(layer.scanLine(y));
    for (int x = 0; x < layer.width(); ++x)
    {
      const int cov = qAlpha(line[x]);
      if (cov == 0) continue;
      /* the alpha this pixel ends at, before it is rounded to a whole one */
      const qreal a = static_cast<qreal>(cov) * opacity;
      line[x] = qRgba(qBound(0, qRound(a*fr), 255),
                      qBound(0, qRound(a*fg), 255),
                      qBound(0, qRound(a*fb), 255),
                      qBound(0, qRound(a), 255));
    }
  }
}

/* Adds a layer to what is already painted. The composition mode isn't the
   default one on purpose: the raster engine adds a premultiplied source to its
   destination without checking that a channel stays under its own alpha, so
   that a source-over of such a layer overflows a channel into the next one as
   soon as the background is light (a background of 250 comes out at 92 instead
   of being clamped). Plus saturates, and is the operation that is meant here. */
static void addLayer(QPainter *painter, const QRectF &rect, const QImage &layer)
{
  painter->save();
  painter->setCompositionMode(QPainter::CompositionMode_Plus);
  painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
  painter->drawImage(rect, layer, QRectF(QPointF(0,0), QSizeF(layer.size())));
  painter->restore();
}

void Style::drawVibrantText(QPainter *painter, const QRect &rect, int talign,
                            const QString &text, const QColor &color) const
{
  if (text.isEmpty() || !rect.isValid() || !color.isValid()) return;

  qreal pixelRatio = painter->device() ? painter->device()->devicePixelRatioF()
                                       : qApp->devicePixelRatio();
  pixelRatio = qMax(pixelRatio, static_cast<qreal>(1));

  /* The layer covers whole device pixels and is added over exactly those pixels,
     so that copying it can't resample the glyphs. A layer that simply began
     wherever the rectangle begins would start between two device pixels as soon
     as the scale factor is fractional, and the copy -- which is deliberately not
     smoothed -- would then move some of its columns and rows by a device pixel,
     which reads as a fraction of one over a whole word. That showed as a
     shortcut hint that shifted when its entry was highlighted and the vibrancy
     was turned off (-> "menu_highlight_text_color"), by an amount that depended
     on the hint and on where it sat, so that only some of them seemed to move. */
  const qreal xDev = static_cast<qreal>(rect.left())*pixelRatio;
  const qreal yDev = static_cast<qreal>(rect.top())*pixelRatio;
  const int left = qFloor(xDev);
  const int top = qFloor(yDev);
  const int right = qCeil(static_cast<qreal>(rect.left()+rect.width())*pixelRatio);
  const int bottom = qCeil(static_cast<qreal>(rect.top()+rect.height())*pixelRatio);
  QImage layer(right-left, bottom-top, QImage::Format_ARGB32_Premultiplied);
  if (layer.isNull()) return;
  layer.setDevicePixelRatio(pixelRatio);
  layer.fill(Qt::transparent);
  {
    QPainter p(&layer);
    p.setFont(painter->font());
    p.setRenderHint(QPainter::TextAntialiasing,
                    painter->testRenderHint(QPainter::TextAntialiasing));
    QColor pen(color);
    /* The glyphs are laid down opaque, so that the layer holds nothing but the
       coverage of their antialiasing, to its full precision. What that coverage
       is worth -- the configured alpha, scaled by the alpha of the color itself,
       so that a color a theme made translucent stays so -- is applied to it
       afterwards, together with the push. Laying them down at that alpha
       instead would quantize the coverage into as many steps as it has units. */
    pen.setAlpha(255);
    p.setPen(pen);
    /* The text keeps the sub-pixel place it has on the surface, so that its
       glyphs are rasterized exactly as they are without a layer. It is given as
       a translation and not as the origin of the rectangle on purpose: the whole
       run is then moved by it, and its glyphs land on the same device pixels as
       they would on the surface at every scale factor -- with a fractional
       origin instead, they still parted from them at a few of those factors. */
    p.translate((xDev - static_cast<qreal>(left))/pixelRatio,
                (yDev - static_cast<qreal>(top))/pixelRatio);
    p.drawText(QRect(0, 0, rect.width(), rect.height()), talign, text);
  }
  pushChannels(layer, color,
               static_cast<qreal>(tspec_.menu_vibrancy_alpha)
                 / static_cast<qreal>(255) * color.alphaF(),
               tspec_.menu_vibrancy_brightness, tspec_.menu_vibrancy_contrast);
  addLayer(painter, QRectF(static_cast<qreal>(left)/pixelRatio,
                           static_cast<qreal>(top)/pixelRatio,
                           static_cast<qreal>(right-left)/pixelRatio,
                           static_cast<qreal>(bottom-top)/pixelRatio),
           layer);
}

void Style::drawVibrantFill(QPainter *painter, const QRectF &rect,
                            const QColor &color) const
{
  if (!rect.isValid() || !color.isValid()) return;

  if (color.alphaF() <= static_cast<qreal>(0)) return;
  QImage layer(1, 1, QImage::Format_ARGB32_Premultiplied);
  layer.fill(qRgba(0, 0, 0, 255)); // covered whole; the rest follows from that
  pushChannels(layer, color,
               static_cast<qreal>(tspec_.menu_vibrancy_alpha)
                 / static_cast<qreal>(255) * color.alphaF(),
               tspec_.menu_vibrancy_brightness, tspec_.menu_vibrancy_contrast);
  addLayer(painter, rect, layer);
}

/* The color a hint is drawn with, which a section heading shares: what the
   theme named for a shortcut, or the disabled text color. */
QColor Style::menuHintColor() const
{
  QColor col;
  if (!tspec_.menu_shortcut_color.isEmpty())
    col = getFromRGBA(tspec_.menu_shortcut_color);
  if (!col.isValid())
    col = getFromRGBA(cspec_.disabledTextColor);
  return col;
}

/* The placeholder of a line edit in a menu (-> PE_PanelLineEdit), drawn as a
   shortcut is: in the color of a hint and, with "menu_vibrancy", added to the
   menu. Qt's own is made transparent (-> polish), and this one is put where Qt
   puts it (-> QLineEdit::paintEvent, Qt 6.12): on a line as high as the font,
   in the contents rectangle less the text margins and the room of the side
   widgets, 2px in from its ends (QLineEditPrivate::horizontalMargin) and
   centered (with QLineEditPrivate::verticalMargin, 1px, when it is aligned to
   the top or the bottom). Qt shows it while the line edit is empty, unless its
   text is centered and it has the focus. */
void Style::drawMenuLineEditPlaceholder(const QLineEdit *lineEdit,
                                        const QStyleOption *option,
                                        QPainter *painter) const
{
  const QString placeholder = lineEdit->placeholderText();
  const Qt::Alignment align = lineEdit->alignment();
  if (placeholder.isEmpty() || !lineEdit->text().isEmpty()
      || ((align & Qt::AlignHCenter) && lineEdit->hasFocus()))
  {
    return;
  }

  QColor col = menuHintColor();
  if (!col.isValid()) return;
  /* as a disabled entry is drawn (-> CE_MenuItem) */
  if (!lineEdit->isEnabled() && tspec_.menu_disabled_opacity >= static_cast<qreal>(0))
    col.setAlphaF(col.alphaF() * tspec_.menu_disabled_opacity);

  /* The side widgets are buttons that Qt puts side by side from each end, and
     it keeps the text clear of as many of them as there are, so that the room
     on a side ends where the innermost of its buttons does. The clear button
     is fading out whenever the placeholder is shown, and Qt gives it no room
     then. */
  QRect r = subElementRect(SE_LineEditContents, option, lineEdit)
            .marginsRemoved(lineEdit->textMargins());
  int leading = 0, trailing = 0;
  const auto buttons = lineEdit->findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly);
  for (const QToolButton *button : buttons)
  {
    if (!button->isVisibleTo(lineEdit)
        || (button->defaultAction()
            && button->defaultAction()->objectName() == QLatin1String("_q_qlineeditclearaction")))
    {
      continue;
    }
    const QRect g = button->geometry();
    if (g.center().x() < lineEdit->width()/2)
      leading = qMax(leading, g.right() + 1);
    else
      trailing = qMax(trailing, lineEdit->width() - g.left());
  }
  r.adjust(leading, 0, -trailing, 0);

  const QFontMetrics fm = lineEdit->fontMetrics();
  const int lineHeight = qMax(fm.boundingRect(placeholder).height(), fm.height());
  int y;
  switch (QStyle::visualAlignment(lineEdit->layoutDirection(), align) & Qt::AlignVertical_Mask)
  {
    case Qt::AlignBottom :
      y = r.y() + r.height() - lineHeight - 1;
      break;
    case Qt::AlignTop :
      y = r.y() + 1;
      break;
    default :
      y = r.y() + (r.height() - lineHeight + 1) / 2;
      break;
  }
  const QRect lineRect(r.x() + 2, y, r.width() - 4, lineHeight);
  if (!lineRect.isValid()) return;

  const int talign = QStyle::visualAlignment(placeholder.isRightToLeft() ? Qt::RightToLeft
                                                                         : Qt::LeftToRight,
                                             align);
  const QString txt = fm.elidedText(placeholder, Qt::ElideRight, lineRect.width());

  painter->save();
  painter->setFont(lineEdit->font());
  if (tspec_.menu_vibrancy)
    drawVibrantText(painter, lineRect, talign, txt, col);
  else
  {
    painter->setOpacity(col.alphaF());
    col.setAlpha(255);
    painter->setPen(col);
    painter->drawText(lineRect, talign, txt);
  }
  painter->restore();
}

void Style::drawMenuSection(QPainter *painter, const QRect &bounds,
                            const QFont &base, const QString &text,
                            const frame_spec &fspec, const label_spec &lspec) const
{
  if (text.isEmpty() || !bounds.isValid()) return;

  const QColor col = menuHintColor();
  if (!col.isValid()) return;

  /* The heading spans the contents of an entry, which is what a separator spans
     too, so that the two line up with each other and with what they separate. */
  const QRect r = labelRect(bounds,fspec,lspec);
  if (!r.isValid()) return;

  /* A heading can't be picked, so it has no mnemonic to underline; the '&' of
     one is dropped rather than drawn. */
  const int talign = Qt::AlignVCenter | Qt::AlignLeft
                     | Qt::TextSingleLine | Qt::TextHideMnemonic;

  painter->save();
  painter->setFont(menuSectionFont(base));
  const QString txt = QFontMetrics(painter->font())
                        .elidedText(text, Qt::ElideRight, r.width());
  if (tspec_.menu_vibrancy)
    drawVibrantText(painter,r,talign,txt,col);
  else
  {
    painter->setPen(col);
    painter->drawText(r,talign,txt);
  }
  painter->restore();
}

void Style::drawMenuSeparator(QPainter *painter, const QRect &bounds,
                              const QColor &color) const
{
  if (!bounds.isValid() || !color.isValid()) return;

  qreal pixelRatio = painter->device() ? painter->device()->devicePixelRatioF()
                                       : qApp->devicePixelRatio();
  pixelRatio = qMax(pixelRatio, static_cast<qreal>(1));

  const qreal mid = static_cast<qreal>(bounds.top())
                    + static_cast<qreal>(bounds.height())/static_cast<qreal>(2);
  /* a line of one device pixel, at the middle of the given rectangle, unless
     the theme asked for a thickness -- which is centered on that middle */
  qreal thickness = static_cast<qreal>(1)/pixelRatio;
  qreal y = snapToDevice(mid, pixelRatio);
  if (tspec_.menu_separator_thickness > static_cast<qreal>(0))
  {
    thickness = qMax(tspec_.menu_separator_thickness, thickness);
    y = snapToDevice(mid - thickness/static_cast<qreal>(2), pixelRatio);
  }
  const qreal x = snapToDevice(bounds.left(), pixelRatio);
  const qreal w = snapToDevice(bounds.left() + bounds.width(), pixelRatio) - x;
  const QRectF line(x, y, w, thickness);
  if (tspec_.menu_vibrancy)
    drawVibrantFill(painter, line, color);
  else
    painter->fillRect(line, color);
}

void Style::drawMenuSeparatorItem(QPainter *painter, const QRect &bounds,
                                  const frame_spec &fspec, const label_spec &lspec,
                                  const indicator_spec &dspec,
                                  const QWidget *widget, bool combo) const
{
  if (!bounds.isValid()) return;

  /* A separator that is drawn with an SVG element can't reach the borders of
     a menu whose items are spread, because the element has its own transparent
     margins. So, it can also be drawn here. */
  const QColor sepCol = getFromRGBA(tspec_.menu_separator_color);
  if (sepCol.isValid())
  {
    /* When the items are spread, it reaches the borders of the menu, as the
       SVG element can't. Otherwise it is aligned with the contents of an item
       -- from 2px before the column an item starts with (its check mark, its
       icon or its text, whichever comes first) to 2px after the end of its
       shortcut hint -- so that it separates the list instead of cutting the
       menu in two. */
    QRect sepRect = bounds;
    if (!tspec_.spread_menuitems)
    {
      const QRect cr = labelRect(bounds,fspec,lspec);
      if (cr.isValid())
      {
        const int l = qMax(bounds.left(), cr.left()-2);
        const int r = qMin(bounds.right(), cr.right()+2);
        if (l < r)
        {
          sepRect.setLeft(l);
          sepRect.setRight(r);
        }
      }
    }
    drawMenuSeparator(painter,sepRect,sepCol);
    drawMenuOutlineOverItem(painter,bounds,widget);
  }
  else
  {
    renderElement(painter,dspec.element+"-separator",bounds);
    if (combo) // its delegate covers the whole item
      drawMenuOutlineOverItem(painter,bounds,widget);
  }
}

void Style::drawMenuOutline(QPainter *painter, const QRect &bounds) const
{
  qreal pixelRatio = painter->device() ? painter->device()->devicePixelRatioF()
                                       : qApp->devicePixelRatio();
  pixelRatio = qMax(pixelRatio, static_cast<qreal>(1));
  drawMenuOutline(painter, deviceRect(bounds, pixelRatio), pixelRatio);
}

void Style::drawMenuOutline(QPainter *painter, const QRect &devBounds,
                            qreal pixelRatio) const
{
  if (!devBounds.isValid() || !hasMenuOutlines())
    return;

  const QString group = KSL("Menu");
  frame_spec fspec = getFrameSpec(group);
  fspec.expansion = 0;
  const interior_spec ispec = getInteriorSpec(group);

  int side = 0, pad = 0;
  const QPixmap tiles = menuOutlineTiles(fspec, ispec, pixelRatio, &side, &pad,
                                         devBounds.size());
  if (tiles.isNull() || side <= 0) return;
  /* the tiles are padded but transparent there */
  drawShadowTiles(painter, devBounds.adjusted(-pad,-pad,pad,pad),
                  tiles, side, pixelRatio);
}

void Style::drawShadowedMenuPanel(QPainter *painter, const QRect &bounds) const
{
  if (realMenuShadow_.count() != 4 || !bounds.isValid())
    return;

  const QString group = KSL("Menu");
  frame_spec fspec = getFrameSpec(group);
  fspec.expansion = 0;
  const interior_spec ispec = getInteriorSpec(group);

  /* with a rendered shadow, the reserved margin is the same on all sides */
  const int depth = realMenuShadow_.at(0);
  const QRect R = bounds.marginsRemoved(QMargins(depth,depth,depth,depth));
  if (!R.isValid()) return;

  qreal pixelRatio = painter->device() ? painter->device()->devicePixelRatioF()
                                       : qApp->devicePixelRatio();
  pixelRatio = qMax(pixelRatio, static_cast<qreal>(1));

  const QRect devR = deviceRect(R, pixelRatio);
  const int depthDev = qRound(static_cast<qreal>(depth)*pixelRatio);

  /* the compositor draws the shadow outside the menu; the margin is only a
     clearance from the screen edges then (-> menuShadowReserve) */
  int side = 0;
  const QPixmap tiles = compositorMenuShadow_
                        ? QPixmap()
                        : menuShadowTiles(fspec, ispec, depth, pixelRatio, &side,
                                          devR.size());
  if (!tiles.isNull() && side > 0)
  {
    drawShadowTiles(painter, devR.adjusted(-depthDev,-depthDev,depthDev,depthDev),
                    tiles, side, pixelRatio);
  }

  /* and now, the menu itself, with its own (crisp) frame */
  const bool reduceOpacity(tspec_.reduce_menu_opacity > 0);
  if (reduceOpacity)
  {
    painter->save();
    painter->setOpacity(1.0 - static_cast<qreal>(tspec_.reduce_menu_opacity)/100.0);
  }
  /* The background covers exactly the rectangle of the menu items, so that the
     inner outline -- which is its outermost ring -- is drawn over the menu
     itself and the items can reach it (they are drawn over it and it is drawn
     again over them, at CE_MenuItem). The outer outline is grown around it. */
  QPixmap panel;
  if (tspec_.menu_radius > static_cast<qreal>(0)
      || getFromRGBA(tspec_.menu_background_color).isValid()
      || tspec_.menu_glass // its light is added to the pixmap
      || static_cast<qreal>(qRound(pixelRatio)) != pixelRatio)
  { // see the note in menuPanelPixmap()
    panel = menuPanelPixmap(fspec, ispec, devR.size(), pixelRatio);
  }
  if (!panel.isNull())
  {
    painter->drawPixmap(QRectF(static_cast<qreal>(devR.left())/pixelRatio,
                               static_cast<qreal>(devR.top())/pixelRatio,
                               static_cast<qreal>(panel.width())/pixelRatio,
                               static_cast<qreal>(panel.height())/pixelRatio),
                        panel, QRectF(panel.rect()));
  }
  else
  {
    if (!renderInterior(painter,R,fspec,ispec,ispec.element+"-normal"))
      painter->fillRect(interiorRect(R,fspec), standardPalette().color(QPalette::Window));
    renderFrame(painter,R,fspec,fspec.element+"-normal");
  }
  if (reduceOpacity)
    painter->restore();

  /* the outlines aren't affected by the menu opacity */
  drawMenuOutline(painter, devR, pixelRatio);
}

/* The panel of a menu that has no rendered shadow, with the corner radius and
   the plain background of the theme. Returns false if the theme wants neither
   of them (so that the SVG element is drawn as before) or nothing is drawn. */
bool Style::drawRoundedMenuPanel(QPainter *painter, const QRect &bounds,
                                 const frame_spec &fspec,
                                 const interior_spec &ispec) const
{
  if ((tspec_.menu_radius <= static_cast<qreal>(0)
       && !getFromRGBA(tspec_.menu_background_color).isValid()
       && !tspec_.menu_glass)
      || !bounds.isValid())
  {
    return false;
  }

  qreal pixelRatio = painter->device() ? painter->device()->devicePixelRatioF()
                                       : qApp->devicePixelRatio();
  pixelRatio = qMax(pixelRatio, static_cast<qreal>(1));
  const QRect dev = deviceRect(bounds, pixelRatio);
  const QPixmap panel = menuPanelPixmap(fspec, ispec, dev.size(), pixelRatio);
  if (panel.isNull()) return false;
  painter->drawPixmap(QRectF(static_cast<qreal>(dev.left())/pixelRatio,
                             static_cast<qreal>(dev.top())/pixelRatio,
                             static_cast<qreal>(panel.width())/pixelRatio,
                             static_cast<qreal>(panel.height())/pixelRatio),
                      panel, QRectF(panel.rect()));
  return true;
}

bool Style::menuPanelRect(const QWidget *widget, QRect &R, bool *hasShadow,
                          bool *translucent) const
{
  if (hasShadow) *hasShadow = false;
  if (translucent) *translucent = false;
  if (widget == nullptr) return false;

  /* The rectangle of the popup, in the coordinates of the painter, and the
     popup itself, whose translucency decides how its panel is drawn. */
  QRect popupRect;
  const QWidget *popup = nullptr;
  if (const QMenu *menu = qobject_cast<const QMenu*>(widget))
  {
    popup = menu;
    popupRect = menu->rect();
  }
  else if (const QComboBox *combo = qobject_cast<const QComboBox*>(widget))
  { /* The items of a combo popup are drawn by a delegate, on the viewport of
       its view, and the widget that is given here is the combo box itself
       (-> QComboMenuDelegate::paint). Its container is inset by its frame, so
       that the borders are inside the viewport. */
    if (!tspec_.combo_menu) return false;
    QAbstractItemView *view = combo->view();
    QWidget *vp = view ? view->viewport() : nullptr;
    QWidget *container = view ? view->parentWidget() : nullptr;
    if (vp == nullptr || container == nullptr
        || !container->inherits("QComboBoxPrivateContainer"))
    {
      return false;
    }
    popup = container;
    popupRect = QRect(-vp->mapTo(container, QPoint(0,0)), container->size());
  }
  else return false;
  if (!popupRect.isValid()) return false;

  /* A shadow is cast around the borders, inside the margin that
     "realMenuShadow_" reserves; without one, they are the whole rectangle. */
  const bool shadow(!tspec_.shadowless_popup && !noComposite_
                    && menuShadow_.count() == 4
                    && translucentWidgets_.contains(popup)
                    /* detached menus may come here (-> setSurfaceFormat) */
                    && !popup->testAttribute(Qt::WA_X11NetWmWindowTypeMenu));
  if (hasShadow) *hasShadow = shadow;
  /* as PE_PanelMenu decides whether its panel is drawn into a pixmap */
  if (translucent)
  {
    *translucent = !noComposite_ && translucentWidgets_.contains(popup)
                   && !popup->testAttribute(Qt::WA_X11NetWmWindowTypeMenu);
  }
  R = popupRect;
  if (shadow && realMenuShadow_.count() == 4)
  {
    R = popupRect.marginsRemoved(QMargins(realMenuShadow_.at(0), realMenuShadow_.at(1),
                                          realMenuShadow_.at(2), realMenuShadow_.at(3)));
  }
  return R.isValid();
}

void Style::drawMenuOutlineOverItem(QPainter *painter, const QRect &itemRect,
                                    const QWidget *widget) const
{
  /* the rim of a glass menu is drawn again too */
  const bool rim = tspec_.menu_glass
                   && tspec_.menu_glass_rim_depth > static_cast<qreal>(0)
                   && tspec_.menu_glass_rim_light > static_cast<qreal>(0);
  if (widget == nullptr || !itemRect.isValid() || (!hasMenuOutlines() && !rim))
    return;

  /* The outlines are drawn with a rendered shadow -- around the menu, which
     leaves the space that "realMenuShadow_" reserves -- or with no shadow at
     all, inside the whole rectangle. They aren't drawn with the SVG shadow
     elements, which have their own borders (-> PE_PanelMenu). */
  QRect R;
  bool hasShadow = false, translucent = false;
  if (!menuPanelRect(widget, R, &hasShadow, &translucent)) return;
  if (hasShadow && !renderedMenuShadow_) return;

  /* nothing to do if the item can't reach the outlines */
  const int reach = static_cast<int>(tspec_.menu_outline_width
                                     + (tspec_.menu_glass
                                        ? tspec_.menu_glass_rim_depth
                                        : tspec_.menu_inner_outline_width)
                                     + tspec_.menu_radius) + 1;
  if (R.adjusted(reach,reach,-reach,-reach).contains(itemRect))
    return;

  painter->save();
  painter->setClipRect(itemRect, Qt::IntersectClip);
  drawMenuOutline(painter, R);
  painter->restore();

  /* The rim is added over the item from a layer that holds its light alone,
     for the device pixels of the item. Its glow isn't: it is a part of the
     surface, which the item covers, as a highlight covers it in the dock. The
     light is only on the surface of a translucent menu (-> menuPanelPixmap). */
  if (!rim || !translucent) return;
  qreal pixelRatio = painter->device() ? painter->device()->devicePixelRatioF()
                                       : qApp->devicePixelRatio();
  pixelRatio = qMax(pixelRatio, static_cast<qreal>(1));
  const QRect devR = deviceRect(R, pixelRatio);
  const QRect devItem = deviceRect(itemRect.intersected(R), pixelRatio).intersected(devR);
  if (devItem.isEmpty()) return;
  QImage layer(devItem.size(), QImage::Format_ARGB32_Premultiplied);
  if (layer.isNull()) return;
  layer.fill(Qt::transparent);
  addMenuGlassLight(layer, devItem.topLeft() - devR.topLeft(), devR.size(),
                    pixelRatio, false);
  painter->save();
  painter->setClipRect(itemRect, Qt::IntersectClip);
  addLayer(painter, QRectF(static_cast<qreal>(devItem.left())/pixelRatio,
                           static_cast<qreal>(devItem.top())/pixelRatio,
                           static_cast<qreal>(devItem.width())/pixelRatio,
                           static_cast<qreal>(devItem.height())/pixelRatio),
           layer);
  painter->restore();
}

void Style::renderSliderTick(QPainter *painter,
                             const QString &element,
                             const QRect &ticksRect,
                             const int interval,
                             const int available,
                             const int min,
                             const int max,
                             bool above,
                             bool inverted) const
{
  if (!ticksRect.isValid() || interval < 1)
    return;

  QSvgRenderer *renderer = 0;
  QString _element(element);

  if (themeRndr_ && themeRndr_->isValid()
      && (themeRndr_->elementExists(_element)
          || (_element.contains(KL1("-inactive"))
              && themeRndr_->elementExists(_element.remove(KL1("-inactive"))))))
  {
    renderer = themeRndr_;
  }
  else if (defaultRndr_ && defaultRndr_->isValid()
           && defaultRndr_->elementExists(_element.remove(KL1("-inactive"))))
  {
    renderer = defaultRndr_;
  }
  else
    return;

  int thickness = 1;
  int len = pixelMetric(PM_SliderLength);
  int x = ticksRect.x();
  int y = ticksRect.y();
  if (!above)
  {
    painter->save();
    QTransform m;
    m.translate(2*x+ticksRect.width(), 0);
    m.scale(-1,1);
    painter->setTransform(m, true);
  }
  int current = min;
  while (current <= max)
  {
    const int position = sliderPositionFromValue(min,max,current,available,inverted) + len/2;
    renderer->render(painter,_element,QRect(x,
                                            y+position,
                                            SLIDER_TICK_SIZE,
                                            thickness));

    current += interval;
  }
  if (!above)
    painter->restore();
}

void Style::renderFrame(QPainter *painter,
                        const QRect &bounds, // frame bounds
                        frame_spec fspec, // frame spec
                        const QString &element, // frame SVG element
                        int d, // distance of the attached tab from the edge
                        int l, // length of the attached tab
                        int f1, // width of tab's left frame
                        int f2, // width of tab's right frame
                        int tp, // tab position
                        bool grouped, // is among grouped similar widgets?
                        bool usePixmap, // first make a QPixmap for drawing
                        bool drawBorder // draw a border with maximum rounding if possible
                       ) const
{
  if (!bounds.isValid() || !fspec.hasFrame || painter->opacity() == 0)
    return;

  int x0,y0,x1,y1,w,h;
  bounds.getRect(&x0,&y0,&w,&h);
  /* for "historical" reasons, we have to add 1
     (-> QRect documentation) */
  x1 = bounds.bottomRight().x() + 1;
  y1 = bounds.bottomRight().y() + 1;

  int Left = 0, Top = 0, Right = 0, Bottom = 0;

  bool isInactive(false);
  QString state;
  QStringList list = element.split(KSL("-"));
  int count = list.count();
  if (count > 2 && list.at(count - 1) == "inactive")
  {
    state = "-" + list.at(count - 2);
    isInactive = true;
  }
  else if (count > 1)
  {
    state = "-" + list.at(count - 1);
    static const QStringList states = {KSL("-normal"), KSL("-focused"), KSL("-pressed"), KSL("-toggled"), KSL("-disabled")}; // the disabled state is for CE_ProgressBarContents
    if (!states.contains(state))
      state = QString();
  }

  // search for expanded frame element
  QString realElement = fspec.expandedElement;
  if (fspec.expansion <= 0 || realElement.isEmpty())
    realElement = element;
  else if (!state.isEmpty())
  {
    realElement += state;
    if (isInactive)
      realElement += "-inactive";
  }
  else if (element.endsWith(KL1("-default"))) // default button
    realElement += "-default";
  else if (element.endsWith(KL1("-focus"))) // focus element
    realElement += "-focus";

  QString element1(realElement); // the element that will be drawn
  QString element0(realElement); // used just for checking
  element0 = "expand-"+element0;
  bool isHAttached(fspec.isAttached && fspec.HPos != 2);
  if (isHAttached)
    grouped = true;
  int e = grouped ? h : qMin(h,w);
  bool drawExpanded = false;

  /* WARNING: The following conditions cover all cases
              and should not be changed without due care. */

  /* still round the corners if the "expand-" element is found */
  if (fspec.expansion > 0
      && ((e <= fspec.expansion && (isHAttached ? 2*w >= h : (!grouped || w >= h)))
          || (themeRndr_ && themeRndr_->isValid()
              && (themeRndr_->elementExists(element0.remove(KL1("-inactive")))
                  // fall back to the normal state
                  || (!state.isEmpty()
                      && themeRndr_->elementExists(element0.replace(state,KL1("-normal"))))))))
  {
    drawExpanded = true; // can change below
  }
  if (/*!isLibreoffice_ &&*/ drawExpanded
      && (!fspec.isAttached || fspec.VPos == 2) // no vertical attachment
      && (h <= 2*w || (fspec.HPos != 1 && fspec.HPos != -1)
          /* when there's enough space for a small frame expansion */
          || fspec.expansion < 2*qMin(h,w)))
  {
    /* drawExpanded remains true */
    fspec.left = fspec.leftExpanded;
    fspec.right = fspec.rightExpanded;
    fspec.top = fspec.topExpanded;
    fspec.bottom = fspec.bottomExpanded;

    bool topElementMissing(!drawBorder);
    /* find the element that should be drawn (element1) */
    element0 = "border-"+realElement;
    if (drawBorder && themeRndr_ && themeRndr_->isValid()
        && (themeRndr_->elementExists(element0.remove(KL1("-inactive")) + KL1("-top"))
            || (!state.isEmpty() && themeRndr_->elementExists(element0.replace(state,KL1("-normal"))
                                                              + KL1("-top")))))
    {
      element1 = element0;
      if (isInactive)
        element1 = element1 + "-inactive";
    }
    else
    {
      element0 = "expand-"+realElement;
      if (themeRndr_ && themeRndr_->isValid()
          && (themeRndr_->elementExists(element0.remove(KL1("-inactive")) + KL1("-top"))
              || (!state.isEmpty() && themeRndr_->elementExists(element0.replace(state,KL1("-normal"))
                                                                + KL1("-top")))))
      {
        element1 = element0;
        if (isInactive)
          element1 = element1 + "-inactive";
        drawBorder = false;
      }
      else
      {
        drawBorder = false; // don't waste CPU time
        topElementMissing = true;
      }
    }

    /* find the main sizes for drawing expanded frames */
    e = qMin(e,fspec.expansion);
    int H = h;
    if (grouped) H = e;
    if (!isHAttached)
    {
      /* to get smoother gradients, we use QTransform in this special case
         but not when the rect is grouped (as in grouped toolbuttons inside
         vertical toolbars or small progressbar indicators) */
      if (h > w && !grouped && !topElementMissing)
      {
        QRect r;
        r.setRect(y0, x0, h, w);
        QTransform m;
        m.scale(-1,1);
        m.rotate(90);
        painter->save();
        painter->setTransform(m, true);
        renderFrame(painter,r,fspec,realElement,d,l,f1,f2,tp,grouped,usePixmap);
        painter->restore();
        return;
      }
      if (h > w/* && grouped*/)
        e = qMin(e,w);  // only here e may be greater than w
      if (e%2 == 0)
      {
        Left = Top = Right = Bottom = e/2;
      }
      else
      {
        Left = Top = (e+1)/2;
        Right = Bottom = (e-1)/2;
      }
    }
    else
    {
      if (H%2 == 0)
      {
        Top = Bottom = H/2;
      }
      else
      {
        Top = (H+1)/2;
        Bottom = (H-1)/2;
      }
      if (fspec.HPos == -1)
        Left = Top;
      else if (fspec.HPos == 1)
        Right = Top;
    }
  }
  else
  {
    element1 = element;
    drawBorder = false;
    drawExpanded = false;
    Left = fspec.left;
    Right = fspec.right;
    Top = fspec.top;
    Bottom = fspec.bottom;

    /* extreme cases */
    if (fspec.left + fspec.right > w)
    {
      if (isHAttached)
      {
        if (fspec.HPos == -1)
        {
          if (fspec.left > w) Left = w;
        }
        else if (fspec.HPos == 1)
        {
          if (fspec.right > w) Right = w;
        }
      }
      else
      {
        if (w%2 == 0)
        {
          Left = Right = w/2;
        }
        else
        {
          Left = (w+1)/2;
          Right = (w-1)/2;
        }
      }
    }
    if (fspec.top + fspec.bottom > h)
    {
      if (fspec.isAttached && fspec.VPos != 2)
      {
        if (fspec.VPos == -1)
        {
          if (fspec.top > h) Top = h;
        }
        else if (fspec.VPos == 1)
        {
          if (fspec.bottom > h) Bottom = h;
        }
      }
      else
      {
        if (h%2 == 0)
        {
          Top = Bottom = h/2;
        }
        else
        {
          Top = (h+1)/2;
          Bottom = (h-1)/2;
        }
      }
    }

    if (Left == 0 && Top == 0 && Right == 0 && Bottom == 0) return;
  }

  if (!fspec.isAttached || (fspec.HPos == 2 && fspec.VPos == 2))
  {
    /*********
     ** Top **
     *********/
    if (l > 0 && tp == QTabWidget::North)
    {
      renderElement(painter,element1+"-top",
                    QRect(x0+Left,
                          y0,
                          d-x0-Left,
                          Top),
                    fspec.ps,0,usePixmap);
      renderElement(painter,element1+"-top",
                    QRect(d+l,
                          y0,
                          x0+w-Left-d-l,
                          Top),
                    fspec.ps,0,usePixmap);
     /* left and right junctions */
     if (d-x0-Left >= 0)
       renderElement(painter,element1+"-top-leftjunct",
                      QRect(d,
                            y0,
                            f1,
                            Top),
                      0,0,usePixmap);
     if (x0+w-Left-d-l >= 0)
       renderElement(painter,element1+"-top-rightjunct",
                      QRect(d+l-f2,
                            y0,
                            f2,
                            Top),
                      0,0,usePixmap);
    }
    else
      renderElement(painter,element1+"-top",
                    QRect(x0+Left,y0,w-Left-Right,Top),
                    fspec.ps,0,usePixmap);

    /************
     ** Bottom **
     ************/
    if (l > 0 && tp == QTabWidget::South)
    {
      renderElement(painter,element1+"-bottom",
                    QRect(x0+Left,
                          y1-Bottom,
                          d-x0-Left,
                          Bottom),
                    fspec.ps,0,usePixmap);
      renderElement(painter,element1+"-bottom",
                    QRect(d+l,
                          y1-Bottom,
                          x0+w-Left-d-l,
                          Bottom),
                    fspec.ps,0,usePixmap);
      if (d-x0-Left >= 0)
        renderElement(painter,element1+"-bottom-leftjunct",
                      QRect(d,
                            y1-Bottom,
                            f2,
                            Bottom),
                      0,0,usePixmap);
      if (x0+w-Left-d-l >= 0)
        renderElement(painter,element1+"-bottom-rightjunct",
                      QRect(d+l-f1,
                            y1-Bottom,
                            f1,
                            Bottom),
                      0,0,usePixmap);
    }
    else
      renderElement(painter,element1+"-bottom",
                    QRect(x0+Left,y1-Bottom,w-Left-Right,Bottom),
                    fspec.ps,0,usePixmap);

    /**********
     ** Left **
     **********/
    if (l > 0 && tp == QTabWidget::West)
    {
      renderElement(painter,element1+"-left",
                    QRect(x0,
                          y0+Top,
                          Left,
                          d-y0-Top),
                    0,fspec.ps,usePixmap);
      renderElement(painter,element1+"-left",
                    QRect(x0,
                          d+l,
                          Left,
                          y0+h-Bottom-d-l),
                    0,fspec.ps,usePixmap);
      if (y0+h-Bottom-d-l >= 0)
        renderElement(painter,element1+"-left-leftjunct",
                      QRect(x0,
                            d+l-f2,
                            Left,
                            f2),
                      0,0,usePixmap);
      if (d-y0-Top >= 0)
        renderElement(painter,element1+"-left-rightjunct",
                      QRect(x0,
                            d,
                            Left,
                            f1),
                      0,0,usePixmap);
    }
    else
      renderElement(painter,element1+"-left",
                    QRect(x0,y0+Top,Left,h-Top-Bottom),
                    0,fspec.ps,usePixmap);

    /***********
     ** Right **
     ***********/
    if (l > 0 && tp == QTabWidget::East)
    {
      renderElement(painter,element1+"-right",
                    QRect(x1-Right,
                          y0+Top,
                          Right,
                          d-y0-Top),
                    0,fspec.ps,usePixmap);
      renderElement(painter,element1+"-right",
                    QRect(x1-Right,
                          d+l,
                          Right,
                          y0+h-Bottom-d-l),
                    0,fspec.ps,usePixmap);
      if (d-y0-Top >= 0)
        renderElement(painter,element1+"-right-leftjunct",
                      QRect(x1-Right,
                            d,
                            Right,
                            f1),
                      0,0,usePixmap);
      if (y0+h-Bottom-d-l >= 0)
        renderElement(painter,element1+"-right-rightjunct",
                      QRect(x1-Right,
                            d+l-f2,
                            Right,
                            f2),
                      0,0,usePixmap);
    }
    else
      renderElement(painter,element1+"-right",
                    QRect(x1-Right,y0+Top,Right,h-Top-Bottom),
                    0,fspec.ps,usePixmap);

    /*************
     ** Topleft **
     *************/
    QString  _element = element1+"-topleft";
    if (l > 0)
    {
      if (tp == QTabWidget::North && d < Left)
        _element = element1+"-left";
      else if (tp == QTabWidget::West && d < Top)
        _element = element1+"-top";
    }
    renderElement(painter,_element,
                  QRect(x0,y0,Left,Top),
                  0,0,usePixmap);

    /**************
     ** Topright **
     **************/
    _element = element1+"-topright";
    if (l > 0)
    {
      if (tp == QTabWidget::North && w-d-l < Right)
        _element = element1+"-right";
      else if (tp == QTabWidget::East && d < Top)
        _element = element1+"-top";
    }
    renderElement(painter,_element,
                  QRect(x1-Right,y0,Right,Top),
                  0,0,usePixmap);

    /****************
     ** Bottomleft **
     ****************/
    _element = element1+"-bottomleft";
    if (l > 0)
    {
      if (tp == QTabWidget::South && d < Left)
        _element = element1+"-left";
      else if (tp == QTabWidget::West && h-d-l < Bottom)
        _element = element1+"-bottom";
    }
    renderElement(painter,_element,
                  QRect(x0,y1-Bottom,Left,Bottom),
                  0,0,usePixmap);

    /*****************
     ** Bottomright **
     *****************/
    _element = element1+"-bottomright";
    if (l > 0)
    {
      if (tp == QTabWidget::South && w-d-l < Right)
        _element = element1+"-right";
      else if (tp == QTabWidget::East && h-d-l < Bottom)
        _element = element1+"-bottom";
    }
    renderElement(painter,_element,
                  QRect(x1-Right,y1-Bottom,Right,Bottom),
                  0,0,usePixmap);
  }
  else // with attachment
  {
    if (fspec.HPos == 0 && fspec.VPos == 0)
      return;

    /* to simplify calculations, we first get margins */
    int left = 0, right = 0, top = 0, bottom = 0;
    if (fspec.HPos == -1 || fspec.HPos == 2)
      left = Left;
    if (fspec.HPos == 1 || fspec.HPos == 2)
      right = Right;
    if (fspec.VPos == -1  || fspec.VPos == 2)
      top = Top;
    if (fspec.VPos == 1 || fspec.VPos == 2)
      bottom = Bottom;

    /*********
     ** Top **
     *********/
    if (top > 0)
    {
      renderElement(painter,element1+"-top",
                    QRect(x0+left,y0,w-left-right,top),
                    fspec.ps,0,usePixmap);

      // topleft corner
      if (left > 0)
        renderElement(painter,element1+"-topleft",
                      QRect(x0,y0,left,top),
                      0,0,usePixmap);
      // topright corner
      if (right > 0)
        renderElement(painter,element1+"-topright",
                      QRect(x1-right,y0,right,top),
                      0,0,usePixmap);
    }

    /************
     ** Bottom **
     ************/
    if (bottom > 0)
    {
      renderElement(painter,element1+"-bottom",
                    QRect(x0+left,y1-bottom,w-left-right,bottom),
                    fspec.ps,0,usePixmap);

      // bottomleft corner
      if (left > 0)
        renderElement(painter,element1+"-bottomleft",
                      QRect(x0,y1-bottom,left,bottom),
                      0,0,usePixmap);
      // bottomright corner
      if (right > 0)
        renderElement(painter,element1+"-bottomright",
                      QRect(x1-right,y1-bottom,right,bottom),
                      0,0,usePixmap);
    }

    /**********
     ** Left **
     **********/
    if (left > 0)
      renderElement(painter,element1+"-left",
                    QRect(x0,y0+top,left,h-top-bottom),
                    0,fspec.ps,usePixmap);

    /***********
     ** Right **
     ***********/
    if (right > 0)
      renderElement(painter,element1+"-right",
                    QRect(x1-right,y0+top,right,h-top-bottom),
                    0,fspec.ps,usePixmap);
  }


  if (drawExpanded && Top + Bottom != h) // when needed and there is space...
  { // ... draw the "interior"
    if (grouped && fspec.isAttached)
    {
      if (fspec.HPos == 0)
        Right = Left = 0;
      else if (fspec.HPos == -1)
        Right = 0;
      else if (fspec.HPos == 1)
        Left = 0;
    }
    renderElement(painter,element1,
                  bounds.adjusted(Left,Top,-Right,-Bottom),
                  0,0,usePixmap);
  }
  if (drawBorder) // draw inside this rectangle to make a border
  {
    /* the expansion should be less here; otherwise, the border wouldn't be smooth */
    frame_spec Fspec = fspec;
    Fspec.expansion = fspec.expansion - fspec.top - fspec.bottom;
    if (Fspec.expansion <= 0) Fspec.expansion = 1;
    renderFrame(painter,
                bounds.adjusted((fspec.isAttached && (fspec.HPos == 1 || fspec.HPos == 0)) ? 0 : fspec.left,
                                fspec.top,
                                (fspec.isAttached && (fspec.HPos == -1 || fspec.HPos == 0)) ?  0: -fspec.right,
                                -fspec.bottom),
                Fspec,element,d,l,f1,f2,tp,grouped,usePixmap,false); // this time, don't draw any border
  }
}

bool Style::renderInterior(QPainter *painter,
                           const QRect &bounds, // frame bounds
                           const frame_spec &fspec, // frame spec
                           const interior_spec &ispec, // interior spec
                           const QString &element, // interior SVG element
                           bool grouped, // is among grouped similar widgets?
                           bool usePixmap // first make a QPixmap for drawing
                          ) const
{
  if (!bounds.isValid() || !ispec.hasInterior || painter->opacity() == 0)
    return false;

  int w = bounds.width(); int h = bounds.height();
  if (/*!isLibreoffice_ &&*/ fspec.expansion > 0 && !ispec.element.isEmpty())
  {
    bool isHAttached(fspec.isAttached && fspec.HPos != 2);
    if (isHAttached)
      grouped = true;
    int e = grouped ? h : qMin(h,w);
    QString frameElement(fspec.expandedElement);
    if (frameElement.isEmpty())
      frameElement = fspec.element;
    QString element0(element);
    /* the interior used for partial frame expansion has the frame name */
    element0 = element0.remove(KL1("-inactive")).replace(ispec.element, frameElement);
    element0 = "expand-"+element0;
    if (((e <= fspec.expansion && (isHAttached ? 2*w >= h : (!grouped || w >= h)))
         || (themeRndr_ && themeRndr_->isValid()
             && (themeRndr_->elementExists(element0)
                 || themeRndr_->elementExists(element0.replace(KL1("-toggled"),KL1("-normal"))
                                                      .replace(KL1("-pressed"),KL1("-normal"))
                                                      .replace(KL1("-focused"),KL1("-normal"))))))
        && (!fspec.isAttached || fspec.VPos == 2)
        && (h <= 2*w || (fspec.HPos != 1 && fspec.HPos != -1)
            || fspec.expansion < 2*qMin(h,w)))
    {
      return false;
    }
  }

  /* extreme cases */
  if (fspec.isAttached// && (fspec.HPos != 2 || fspec.VPos != 2)
      && ((fspec.HPos == -1 && fspec.left >= w)
          || (fspec.HPos == 1 && fspec.right >= w)
          || (fspec.VPos == -1 && fspec.top >= h)
          || (fspec.VPos == 1 && fspec.bottom >= h)))
  {
      return false;
  }

  return renderElement(painter,element,interiorRect(bounds,fspec),
                       ispec.px,ispec.py,usePixmap);
}

bool Style::renderIndicator(QPainter *painter,
                            const QRect &bounds, // frame bounds
                            const frame_spec &fspec, // frame spec
                            const indicator_spec &dspec, // indicator spec
                            const QString &element, // indicator SVG element
                            Qt::LayoutDirection ld,
                            Qt::Alignment alignment,
                            int vOffset) const
{
  if (!bounds.isValid()) return true;
  QRect interior = interiorRect(bounds,fspec);
  int s;
  if (!interior.isValid())
    s = qMin(bounds.width(), bounds.height());
  else
    s = qMin(interior.width(), interior.height());
  /* make the indicator smaller if there isn't enough space */
  s = qMin(s, dspec.size);

  if (interior.height() - s >= vOffset)
    interior.adjust(0,-vOffset,0,-vOffset);

  return renderElement(painter,element,
                       alignedRect(ld,alignment,QSize(s,s),interior));
}

void Style::renderLabel(
                        const QStyleOption *option,
                        QPainter *painter,
                        const QRect &bounds, // frame bounds
                        const frame_spec &fspec, // frame spec
                        const label_spec &lspec, // label spec
                        int talign, // text alignment
                        const QString &text,
                        QPalette::ColorRole textRole, // text color role
                        int state, // widget state (0->disabled, 1->normal, 2->focused, 3->pressed, 4->toggled)
                        bool isInactive,
                        const QPixmap &px,
                        QSize iconSize,
                        const Qt::ToolButtonStyle tialign, // relative positions of text and icon
                        bool centerLoneIcon, // centered icon with empty text?
                        bool vibrant // add the text to its surface?
                       ) const
{
  // compute text and icon rect
  QRect r;
  if (/*!isPlasma_ &&*/ // we ignore Plasma text margins just for push and tool buttons and menubars
      tialign != Qt::ToolButtonIconOnly
      && (!text.isEmpty() || !centerLoneIcon))
    r = labelRect(bounds,fspec,lspec);
  else
    r = interiorRect(bounds,fspec);

  if (!r.isValid())
    return;

  if (px.isNull() || !iconSize.isValid())
    iconSize = QSize(0,0);

  QRect ricon = r;
  QRect rtext = r;
  Qt::LayoutDirection ld = option->direction;

  if (tialign == Qt::ToolButtonTextBesideIcon)
  {
    ricon = alignedRect(ld,
                        Qt::AlignVCenter | Qt::AlignLeft,
                        iconSize,
                        r);
    rtext = QRect(ld == Qt::RightToLeft ?
                    r.x()
                    : r.x()+iconSize.width() + (px.isNull() ? 0 : lspec.tispace),
                  r.y(),
                  r.width()-ricon.width() - (px.isNull() ? 0 : lspec.tispace),
                  r.height());
  }
  else if (tialign == Qt::ToolButtonTextUnderIcon)
  {
    ricon = alignedRect(ld,
                        Qt::AlignTop | Qt::AlignHCenter,
                        iconSize,
                        r);
    rtext = QRect(r.x(),
                  r.y()+iconSize.height() + (px.isNull() ? 0 : lspec.tispace),
                  r.width(),
                  r.height()-ricon.height() - (px.isNull() ? 0 : lspec.tispace));
  }
  else if (tialign == Qt::ToolButtonIconOnly && !px.isNull())
  {
    /* center the icon considering text margins (r is the interior rect here) */
    int horizOffset = 0, vertOffset = 0;
    if (r.width() > iconSize.width()
        && lspec.left+fspec.left + lspec.right+fspec.right > 0)
    {
      qreal rDiff = static_cast<qreal>(lspec.left+fspec.left - lspec.right-fspec.right)
                    / static_cast<qreal>(lspec.left+fspec.left + lspec.right+fspec.right);
      horizOffset = qRound(static_cast<qreal>(r.width()-iconSize.width()) * rDiff / 2.0);
    }
    if (r.height() > iconSize.height()
        && lspec.top+fspec.top + lspec.bottom+fspec.bottom > 0)
    {
      qreal rDiff = static_cast<qreal>(lspec.top+fspec.top - lspec.bottom-fspec.bottom)
                    / static_cast<qreal>(lspec.top+fspec.top + lspec.bottom+fspec.bottom);
      vertOffset = qRound(static_cast<qreal>(r.height()-iconSize.height()) * rDiff / 2.0);
    }
    ricon = alignedRect(ld,
                        Qt::AlignCenter,
                        iconSize,
                        r.adjusted(horizOffset, vertOffset, horizOffset, vertOffset));
  }

  if (tialign != Qt::ToolButtonIconOnly && text.isEmpty() && !px.isNull() && centerLoneIcon)
  {
    /* center the icon considering text margins (r is the interior rect here) */
    int horizOffset = 0, vertOffset = 0;
    if (r.width() > iconSize.width()
        && lspec.left+fspec.left + lspec.right+fspec.right > 0)
    {
      qreal rDiff = static_cast<qreal>(lspec.left+fspec.left - lspec.right-fspec.right)
                    / static_cast<qreal>(lspec.left+fspec.left + lspec.right+fspec.right);
      horizOffset = qRound(static_cast<qreal>(r.width()-iconSize.width()) * rDiff / 2.0);
    }
    if (r.height() > iconSize.height()
        && lspec.top+fspec.top + lspec.bottom+fspec.bottom > 0)
    {
      qreal rDiff = static_cast<qreal>(lspec.top+fspec.top - lspec.bottom-fspec.bottom)
                    / static_cast<qreal>(lspec.top+fspec.top + lspec.bottom+fspec.bottom);
      vertOffset = qRound(static_cast<qreal>(r.height()-iconSize.height()) * rDiff / 2.0);
    }
    ricon = alignedRect(ld,
                        Qt::AlignCenter,
                        iconSize,
                        r.adjusted(horizOffset, vertOffset, horizOffset, vertOffset));
  }

  if (tialign != Qt::ToolButtonTextOnly && !px.isNull())
  {
    if (!(option->state & State_Enabled))
    {
      qreal opacityPercentage = static_cast<qreal>(hspec_.disabled_icon_opacity);
      if (opacityPercentage < 100)
        drawItemPixmap(painter, ricon, Qt::AlignCenter, translucentPixmap(px, opacityPercentage));
      else
        drawItemPixmap(painter, ricon, Qt::AlignCenter, px);
    }
    else
    {
      qreal tintPercentage = static_cast<qreal>(hspec_.tint_on_mouseover);
      if (tintPercentage > 0 && (option->state & State_MouseOver))
        drawItemPixmap(painter, ricon, Qt::AlignCenter, tintedPixmap(option,px,tintPercentage));
      else
        drawItemPixmap(painter, ricon, Qt::AlignCenter, px);
    }
  }

  if (((isPlasma_ && px.isNull()) // Why do some Plasma toolbuttons pretend to have only icons?
       || tialign != Qt::ToolButtonIconOnly)
      && !text.isEmpty())
  {
    // draw text based on its direction, not based on the layout direction
    painter->save();
    if (text.isRightToLeft())
    {
      painter->setLayoutDirection(Qt::RightToLeft);
      if (option->direction == Qt::LeftToRight)
      {
        if (talign & Qt::AlignLeft)
        {
          talign &= ~Qt::AlignLeft;
          talign |= Qt::AlignRight;
        }
        else if (talign & Qt::AlignRight)
        {
          talign &= ~Qt::AlignRight;
          talign |= Qt::AlignLeft;
        }
      }
    }
    else
    {
      painter->setLayoutDirection(Qt::LeftToRight);
      if (option->direction == Qt::RightToLeft)
      {
        if (talign & Qt::AlignLeft)
        {
          talign &= ~Qt::AlignLeft;
          talign |= Qt::AlignRight;
        }
        else if (talign & Qt::AlignRight)
        {
          talign &= ~Qt::AlignRight;
          talign |= Qt::AlignLeft;
        }
      }
    }

    if (lspec.boldFont)
    {
      QFont f(painter->font());
      f.setWeight(lspec.boldness);
      painter->save();
      painter->setFont(f);
    }
    if (lspec.italicFont)
    {
      QFont f(painter->font());
      f.setItalic(true);
      painter->save();
      painter->setFont(f);
    }

    QColor normalColor = getFromRGBA(lspec.normalColor);
    if (state != 0 && !(isPlasma_ && tialign == Qt::ToolButtonIconOnly))
    {
      QColor txtCol;
      switch (state) {
        case 1:
          if (isInactive)
            txtCol = getFromRGBA(lspec.normalInactiveColor);
          if (!txtCol.isValid())
            txtCol = normalColor;
          break;
        case 2 :
          if (isInactive)
            txtCol = getFromRGBA(lspec.focusInactiveColor);
          if (!txtCol.isValid())
            txtCol = getFromRGBA(lspec.focusColor);
          break;
        case 3 :
          if (isInactive)
            txtCol = getFromRGBA(lspec.pressInactiveColor);
          if (!txtCol.isValid())
            txtCol = getFromRGBA(lspec.pressColor);
          break;
        case 4 :
          if (isInactive)
            txtCol = getFromRGBA(lspec.toggleInactiveColor);
          if (!txtCol.isValid())
            txtCol = getFromRGBA(lspec.toggleColor);
          break;
        default : // -1
          if (isInactive)
            txtCol = getFromRGBA(cspec_.progressInactiveIndicatorTextColor);
          if (!txtCol.isValid())
            txtCol = getFromRGBA(cspec_.progressIndicatorTextColor);
          break;
      }

      if (!txtCol.isValid())
          txtCol = standardPalette().color(isInactive ? QPalette::Inactive
                                                      : QPalette::Active,
                                           textRole);

      if (vibrant)
      { // a text that adds itself has no use for a shadow under it
        drawVibrantText(painter,rtext,talign,text,txtCol);
        if (lspec.boldFont)
          painter->restore();
        if (lspec.italicFont)
          painter->restore();
        painter->restore();
        return;
      }

      if (lspec.hasShadow)
      {
        QColor shadowColor;
        if (isInactive)
        {
          shadowColor = getFromRGBA(lspec.inactiveShadowColor);
          if (!shadowColor.isValid())
            shadowColor = getFromRGBA(lspec.shadowColor);
        }
        else
          shadowColor = getFromRGBA(lspec.shadowColor);

        /* the shadow should have enough contrast with the text */
        if (enoughContrast(txtCol, shadowColor))
        {
          painter->save();
          if (lspec.a < 255)
            shadowColor.setAlpha(lspec.a);
          painter->setOpacity(shadowColor.alphaF());
          shadowColor.setAlpha(255);
          painter->setPen(shadowColor);
          for (int i=0; i<lspec.depth; i++)
          {
            int xShift = lspec.xshift + i * (lspec.xshift < 0 ? -1 : 1);
            int yShift = lspec.yshift + i * (lspec.yshift < 0 ? -1 : 1);
            painter->drawText(rtext.adjusted(xShift,yShift,xShift,yShift),
                              talign,text);
          }
          painter->restore();
        }
      }

      painter->save();
      painter->setOpacity(txtCol.alphaF());
      txtCol.setAlpha(255);
      painter->setPen(txtCol);
      painter->drawText(rtext,talign,text);
      painter->restore();
      if (lspec.boldFont)
        painter->restore();
      if (lspec.italicFont)
        painter->restore();
      painter->restore();
      return;
    }
    /* if this is a dark-and-light theme, the disabled color may not be suitable */
    else if (state == 0
             /* the disabled toggled state of buttons is already handled
                in CE_PushButtonLabel and CE_ToolButtonLabel */
             && (textRole != QPalette::ButtonText
                 || (!(option->state & State_On)
                     && ((option->state & State_Sunken) || !(option->state & State_Selected))))
             && enoughContrast(normalColor, option->palette.color(QPalette::Text)))
    {
      normalColor.setAlpha(102); // 0.4 * normalColor.alpha()
      if (vibrant)
        drawVibrantText(painter,rtext,talign,text,normalColor);
      else
      {
        painter->save();
        painter->setOpacity(normalColor.alphaF());
        normalColor.setAlpha(255);
        painter->setPen(normalColor);
        painter->drawText(rtext,talign,text);
        painter->restore();
      }
      if (lspec.boldFont)
        painter->restore();
      if (lspec.italicFont)
        painter->restore();
      painter->restore();
      return;
    }

    if (vibrant)
    {
      drawVibrantText(painter,rtext,talign,text,
                      option->palette.color(state == 0
                                              ? QPalette::Disabled
                                              : (isInactive ? QPalette::Inactive
                                                            : QPalette::Active),
                                            textRole));
    }
    else
    {
      QCommonStyle::drawItemText(painter,
                                 rtext,
                                 talign,
                                 option->palette,
                                 state == 0 ? false: true,
                                 text,
                                 textRole);
    }

    if (lspec.boldFont)
      painter->restore();
    if (lspec.italicFont)
      painter->restore();
    painter->restore();
  }
}

}

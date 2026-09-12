/*
 * Copyright (C) Pedram Pourang (aka Tsu Jan) 2014-2021 <tsujan2000@gmail.com>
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

#include "Kvantum5.h"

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

/* Cuts the corners of what is drawn inside "bounds", so that the menu gets the
   corner radius that its theme declares with "menu_radius". Everything is in
   device pixels and the painter should be able to clear pixels. */
static void cutMenuCorners(QPainter *painter, const QRectF &bounds, qreal radius)
{
  if (radius <= static_cast<qreal>(0) || !bounds.isValid()) return;
  radius = qMin(radius, qMin(bounds.width(), bounds.height())/static_cast<qreal>(2));
  QPainterPath corners;
  corners.addRect(bounds);
  QPainterPath rounded;
  rounded.addRoundedRect(bounds, radius, radius);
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

   NOTE: The geometry is computed in device pixels and the targets are given as
         real rectangles. Otherwise, with a fractional scale factor, the corner
         tiles would be resampled -- their size in device pixels isn't the
         logical size times the scale factor -- and they would also land on
         fractions of device pixels, which would blur the outlines and leave
         seams between the tiles. */
static void drawShadowTiles(QPainter *painter, const QRect &devBounds,
                            const QPixmap &tiles, int sd, qreal pixelRatio)
{
  const int md = tiles.width() - 2*sd;
  const int l = devBounds.left();
  const int t = devBounds.top();
  const int w = devBounds.width();
  const int h = devBounds.height();
  if (md <= 0 || w < 2*sd || h < 2*sd)
  { // a menu smaller than the tiles (unlikely)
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
    painter->drawPixmap(QRectF(static_cast<qreal>(x)/pixelRatio,
                               static_cast<qreal>(y)/pixelRatio,
                               static_cast<qreal>(w)/pixelRatio,
                               static_cast<qreal>(h)/pixelRatio),
                        tiles, QRectF(source));
  };

  const int r = l + w - sd;
  const int b = t + h - sd;
  const int tw = tiles.width();
  const int th = tiles.height();
  // corners
  blit(l,t,sd,sd, QRect(0,0,sd,sd));
  blit(r,t,sd,sd, QRect(tw-sd,0,sd,sd));
  blit(l,b,sd,sd, QRect(0,th-sd,sd,sd));
  blit(r,b,sd,sd, QRect(tw-sd,th-sd,sd,sd));
  // edges
  blit(l+sd,t,w-2*sd,sd, QRect(sd,0,md,sd));
  blit(l+sd,b,w-2*sd,sd, QRect(sd,th-sd,md,sd));
  blit(l,t+sd,sd,h-2*sd, QRect(0,sd,sd,md));
  blit(r,t+sd,sd,h-2*sd, QRect(tw-sd,sd,sd,md));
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
          || themeRndr_->elementExists(_element.remove(QLatin1String("-inactive")))
          // fall back to the normal state if other states aren't found
          || themeRndr_->elementExists(_element.replace(QLatin1String("-toggled"),QLatin1String("-normal"))
                                               .replace(QLatin1String("-pressed"),QLatin1String("-normal"))
                                               .replace(QLatin1String("-focused"),QLatin1String("-normal")))))
  {
    renderer = themeRndr_;
  }
  /* always use the default SVG image (which doesn't contain
     any object for the inactive state) as fallback */
  else if (defaultRndr_ && defaultRndr_->isValid())
  {
    _element = element;
    if (defaultRndr_->elementExists(_element.remove(QLatin1String("-inactive")))
        // even the default theme may not have all states
        || defaultRndr_->elementExists(_element.replace(QLatin1String("-toggled"),QLatin1String("-normal"))
                                               .replace(QLatin1String("-pressed"),QLatin1String("-normal"))
                                               .replace(QLatin1String("-focused"),QLatin1String("-normal"))))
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
                            int len, const QRect &body, qreal pixelRatio) const
{ // "len" and "body" are in device pixels
  const int size = qMax(1, len);
  QImage shape(size, size, QImage::Format_ARGB32_Premultiplied);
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
    cutMenuCorners(&p, QRectF(body), tspec_.menu_radius*pixelRatio);
  }
  return shape;
}

QPixmap Style::menuShadowTiles(const frame_spec &fspec, const interior_spec &ispec,
                               int depth, qreal pixelRatio, int *cornerSize) const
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
  const int len = 2*side + midDev;
  if (cornerSize) *cornerSize = side;

  /* NOTE: The address of this style object is a part of the key because
           QPixmapCache is shared by the whole app but a style object is
           made anew for each theme. */
  const QString key = QString("kv_menu_shadow-%1-%2-%3-%4-%5-%6-%7-%8-%9-%10")
                      .arg(reinterpret_cast<quintptr>(this))
                      .arg(fspec.element).arg(ispec.element)
                      .arg(fDev).arg(depthDev).arg(radiusDev)
                      .arg(xOffDev).arg(yOffDev)
                      .arg(col.rgba()).arg(pixelRatio);
  QPixmap pixmap;
  if (QPixmapCache::find(key, &pixmap))
    return pixmap;

  /* the shape whose shadow is to be cast */
  const QRect body(depthDev, depthDev, 2*c + midDev, 2*c + midDev);
  const QImage shape = menuShapeMask(fspec, ispec, len, body, pixelRatio);
  if (shape.isNull()) return QPixmap();
  const int size = shape.width();

  QImage img(size, size, QImage::Format_ARGB32_Premultiplied);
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
                                int *cornerSize, int *padding) const
{
  const qreal w1 = qBound(static_cast<qreal>(0), tspec_.menu_outline_width, static_cast<qreal>(8));
  const qreal w2 = qBound(static_cast<qreal>(0), tspec_.menu_inner_outline_width, static_cast<qreal>(8));
  if (w1 + w2 <= static_cast<qreal>(0)) return QPixmap();

  QColor col1 = getFromRGBA(tspec_.menu_outline_color);
  QColor col2 = getFromRGBA(tspec_.menu_inner_outline_color);
  if (!col1.isValid()) col1 = QColor(0, 0, 0, 96);
  if (!col2.isValid()) col2 = QColor(255, 255, 255, 40);

  /* The widths are rounded to whole device pixels -- an outline can't be
     thinner than one of them -- and the opacity is reduced by as much as the
     rounding widened the outline. That way, a fractional width gives a real
     hairline whenever the scale factor allows it. */
  int e1 = 0, e2 = 0;
  outlineWidths(w1, w2, pixelRatio, e1, e2);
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
  const int len = 2*side + midDev;
  if (cornerSize) *cornerSize = side;
  if (padding) *padding = pad;

  const QString key = QString("kv_menu_outline-%1-%2-%3-%4-%5-%6-%7-%8-%9")
                      .arg(reinterpret_cast<quintptr>(this))
                      .arg(fspec.element).arg(ispec.element).arg(fDev)
                      .arg(e1).arg(e2)
                      .arg(col1.rgba()).arg(col2.rgba()).arg(pixelRatio);
  QPixmap pixmap;
  if (QPixmapCache::find(key, &pixmap))
    return pixmap;

  const QRect body(pad, pad, 2*c + midDev, 2*c + midDev);
  const QImage shape = menuShapeMask(fspec, ispec, len, body, pixelRatio);
  if (shape.isNull()) return QPixmap();
  const int size = shape.width();

  /* the outlines are the bands between the shape and its eroded copies */
  QImage img(size, size, QImage::Format_ARGB32_Premultiplied);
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

QPixmap Style::menuPanelPixmap(const frame_spec &fspec, const interior_spec &ispec,
                               const QSize &dev, qreal pixelRatio) const
{ // "dev" is in device pixels
  if (dev.isEmpty()) return QPixmap();

  const QString key = QString("kv_menu_panel-%1-%2-%3-%4-%5-%6-%7-%8")
                      .arg(reinterpret_cast<quintptr>(this))
                      .arg(fspec.element).arg(ispec.element)
                      .arg(dev.width()).arg(dev.height()).arg(pixelRatio)
                      /* the frame widths may be those of the menu margins */
                      .arg(fspec.left + fspec.right).arg(fspec.top + fspec.bottom);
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

  pixmap = QPixmap(dev); // its pixel ratio is 1
  if (pixmap.isNull()) return QPixmap();
  pixmap.fill(Qt::transparent);
  const QRect r(QPoint(0,0), dev);
  {
    QPainter p(&pixmap);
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
    cutMenuCorners(&p, QRectF(r), tspec_.menu_radius*pixelRatio);
  }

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
  QRect panel;
  const QTransform toDev = painter->deviceTransform();
  if (toDev.type() <= QTransform::TxScale
      && toDev.m11() > static_cast<qreal>(0) && toDev.m22() > static_cast<qreal>(0)
      && menuPanelRect(widget, panel))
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
  if (!devBounds.isValid()
      || tspec_.menu_outline_width + tspec_.menu_inner_outline_width
         <= static_cast<qreal>(0))
  {
    return;
  }

  const QString group = QStringLiteral("Menu");
  frame_spec fspec = getFrameSpec(group);
  fspec.expansion = 0;
  const interior_spec ispec = getInteriorSpec(group);

  int side = 0, pad = 0;
  const QPixmap tiles = menuOutlineTiles(fspec, ispec, pixelRatio, &side, &pad);
  if (tiles.isNull() || side <= 0) return;
  /* the tiles are padded but transparent there */
  drawShadowTiles(painter, devBounds.adjusted(-pad,-pad,pad,pad),
                  tiles, side, pixelRatio);
}

void Style::drawShadowedMenuPanel(QPainter *painter, const QRect &bounds) const
{
  if (realMenuShadow_.count() != 4 || !bounds.isValid())
    return;

  const QString group = QStringLiteral("Menu");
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

  int side = 0;
  const QPixmap tiles = menuShadowTiles(fspec, ispec, depth, pixelRatio, &side);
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
       && !getFromRGBA(tspec_.menu_background_color).isValid())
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

bool Style::menuPanelRect(const QWidget *widget, QRect &R, bool *hasShadow) const
{
  if (hasShadow) *hasShadow = false;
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
  if (widget == nullptr || !itemRect.isValid()
      || tspec_.menu_outline_width + tspec_.menu_inner_outline_width
         <= static_cast<qreal>(0))
  {
    return;
  }

  /* The outlines are drawn with a rendered shadow -- around the menu, which
     leaves the space that "realMenuShadow_" reserves -- or with no shadow at
     all, inside the whole rectangle. They aren't drawn with the SVG shadow
     elements, which have their own borders (-> PE_PanelMenu). */
  QRect R;
  bool hasShadow = false;
  if (!menuPanelRect(widget, R, &hasShadow)) return;
  if (hasShadow && !renderedMenuShadow_) return;

  /* nothing to do if the item can't reach the outlines */
  const int reach = static_cast<int>(tspec_.menu_outline_width
                                     + tspec_.menu_inner_outline_width
                                     + tspec_.menu_radius) + 1;
  if (R.adjusted(reach,reach,-reach,-reach).contains(itemRect))
    return;

  painter->save();
  painter->setClipRect(itemRect, Qt::IntersectClip);
  drawMenuOutline(painter, R);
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
          || (_element.contains(QLatin1String("-inactive"))
              && themeRndr_->elementExists(_element.remove(QLatin1String("-inactive"))))))
  {
    renderer = themeRndr_;
  }
  else if (defaultRndr_ && defaultRndr_->isValid()
           && defaultRndr_->elementExists(_element.remove(QLatin1String("-inactive"))))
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
  QStringList list = element.split(QStringLiteral("-"));
  int count = list.count();
  if (count > 2 && list.at(count - 1) == "inactive")
  {
    state = "-" + list.at(count - 2);
    isInactive = true;
  }
  else if (count > 1)
  {
    state = "-" + list.at(count - 1);
    static const QStringList states = {QStringLiteral("-normal"), QStringLiteral("-focused"), QStringLiteral("-pressed"), QStringLiteral("-toggled"), QStringLiteral("-disabled")}; // the disabled state is for CE_ProgressBarContents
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
  else if (element.endsWith(QLatin1String("-default"))) // default button
    realElement += "-default";
  else if (element.endsWith(QLatin1String("-focus"))) // focus element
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
              && (themeRndr_->elementExists(element0.remove(QLatin1String("-inactive")))
                  // fall back to the normal state
                  || (!state.isEmpty()
                      && themeRndr_->elementExists(element0.replace(state,QLatin1String("-normal"))))))))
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
        && (themeRndr_->elementExists(element0.remove(QLatin1String("-inactive")) + QLatin1String("-top"))
            || (!state.isEmpty() && themeRndr_->elementExists(element0.replace(state,QLatin1String("-normal"))
                                                              + QLatin1String("-top")))))
    {
      element1 = element0;
      if (isInactive)
        element1 = element1 + "-inactive";
    }
    else
    {
      element0 = "expand-"+realElement;
      if (themeRndr_ && themeRndr_->isValid()
          && (themeRndr_->elementExists(element0.remove(QLatin1String("-inactive")) + QLatin1String("-top"))
              || (!state.isEmpty() && themeRndr_->elementExists(element0.replace(state,QLatin1String("-normal"))
                                                                + QLatin1String("-top")))))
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
    element0 = element0.remove(QLatin1String("-inactive")).replace(ispec.element, frameElement);
    element0 = "expand-"+element0;
    if (((e <= fspec.expansion && (isHAttached ? 2*w >= h : (!grouped || w >= h)))
         || (themeRndr_ && themeRndr_->isValid()
             && (themeRndr_->elementExists(element0)
                 || themeRndr_->elementExists(element0.replace(QLatin1String("-toggled"),QLatin1String("-normal"))
                                                      .replace(QLatin1String("-pressed"),QLatin1String("-normal"))
                                                      .replace(QLatin1String("-focused"),QLatin1String("-normal"))))))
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

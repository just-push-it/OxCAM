// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SketchEditor.hpp"

#include "Units.hpp"

#include <ocam/foundation/Error.hpp>

#include <QAction>
#include <QApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace ocam::gui {

using document::Sketch;
using document::SketchConstraint;
using document::SketchEntity;
using document::SketchShape;
using K = sketch::ConstraintKind;

namespace {

constexpr double kPickPixels = 9.0;
/// Lines drawn within this of level or upright are made so [rad].
const double kAutoLevel = 2.0 * std::numbers::pi / 180.0;

double cross(const Vec2& a, const Vec2& b) {
    return a.x() * b.y() - a.y() * b.x();
}

double segmentDistance(const Vec2& p, const Vec2& a, const Vec2& b) {
    const Vec2 d = b - a;
    const double len2 = d.squaredNorm();
    const double t = len2 > 0.0 ? std::clamp((p - a).dot(d) / len2, 0.0, 1.0) : 0.0;
    return (p - (a + t * d)).norm();
}

/// Counter-clockwise sweep from `from` to `to` about the origin, in (0, 2 pi].
double sweepOf(const Vec2& from, const Vec2& to) {
    double s = std::atan2(cross(from, to), from.dot(to));
    if (s <= 0.0) {
        s += 2.0 * std::numbers::pi;
    }
    return s;
}

QString glyph(K kind) {
    switch (kind) {
    case K::Coincident:
        return QStringLiteral("●");
    case K::Midpoint:
        return QStringLiteral("M");
    case K::PointOnLine:
    case K::PointOnCircle:
        return QStringLiteral("○");
    case K::Horizontal:
        return QStringLiteral("H");
    case K::Vertical:
        return QStringLiteral("V");
    case K::Parallel:
        return QStringLiteral("∥");
    case K::Perpendicular:
        return QStringLiteral("⊥");
    case K::Equal:
        return QStringLiteral("=");
    case K::Tangent:
        return QStringLiteral("T");
    case K::Concentric:
        return QStringLiteral("◎");
    case K::Symmetric:
        return QStringLiteral("S");
    case K::Fix:
        return QStringLiteral("F");
    default:
        return {};
    }
}

} // namespace

/// The drawing: a view of the sketch plane that pans (middle or right drag) and zooms (wheel).
class SketchCanvas : public QWidget {
public:
    explicit SketchCanvas(SketchEditor& editor) : QWidget(&editor), e_(editor) {
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setMinimumSize(300, 200);
        setObjectName(QStringLiteral("sketchCanvas"));
    }

    /// Shows everything: the sketch and the reference.
    void fit() {
        Vec2 lo(1e300, 1e300);
        Vec2 hi(-1e300, -1e300);
        const auto add = [&](const Vec2& p) {
            lo = lo.cwiseMin(p);
            hi = hi.cwiseMax(p);
        };
        add(Vec2::Zero());
        for (const SketchEntity& en : e_.sketch_.entities) {
            if (en.shape == SketchShape::Point) {
                add(en.at);
            } else if (en.shape == SketchShape::Circle) {
                const Vec2 c = e_.sketch_.point(en.points[0]);
                add(c - Vec2::Constant(en.radius));
                add(c + Vec2::Constant(en.radius));
            }
        }
        for (const geom2d::Polyline& line : e_.reference_) {
            for (const geom2d::Vertex& v : line.vertices()) {
                add(v.p);
            }
        }
        if (hi.x() - lo.x() < 20.0 && hi.y() - lo.y() < 20.0) {
            lo -= Vec2::Constant(50.0);
            hi += Vec2::Constant(50.0);
        }
        centre_ = 0.5 * (lo + hi);
        const double w = std::max(width(), 300);
        const double h = std::max(height(), 200);
        scale_ = 0.85 * std::min(w / (hi.x() - lo.x()), h / (hi.y() - lo.y()));
        update();
    }

    QPointF toScreen(const Vec2& p) const {
        return {width() / 2.0 + (p.x() - centre_.x()) * scale_,
                height() / 2.0 - (p.y() - centre_.y()) * scale_};
    }
    Vec2 toSketch(const QPointF& q) const {
        return {centre_.x() + (q.x() - width() / 2.0) / scale_,
                centre_.y() - (q.y() - height() / 2.0) / scale_};
    }
    double scale() const noexcept { return scale_; }

    /// Where each constraint's label is drawn, on the screen.
    struct Label {
        int id = 0;
        QRectF box;
        QString text;
        QPointF from, to; ///< A dimension's leader (from == to: none).
    };
    std::vector<Label> labels() const {
        std::vector<Label> out;
        const Sketch& s = e_.sketch_;
        std::map<int, int> stacked; // entity -> labels on it so far
        const QFontMetricsF fm(font());
        const auto mid = [&](const SketchEntity& en) -> Vec2 {
            if (en.shape == SketchShape::Point) {
                return en.at;
            }
            if (en.shape == SketchShape::Line) {
                return 0.5 * (s.point(en.points[0]) + s.point(en.points[1]));
            }
            const Vec2 c = s.point(en.points[0]);
            if (en.shape == SketchShape::Circle) {
                return c + en.radius * Vec2(std::cos(0.8), std::sin(0.8));
            }
            const Vec2 a = s.point(en.points[1]) - c;
            const double half = 0.5 * sweepOf(a, s.point(en.points[2]) - c);
            return c + Eigen::Rotation2Dd(half) * a;
        };
        const auto normalOf = [&](const SketchEntity& en) -> Vec2 {
            if (en.shape == SketchShape::Line) {
                const Vec2 d = s.point(en.points[1]) - s.point(en.points[0]);
                return d.norm() > 0.0 ? Vec2(-d.y(), d.x()).normalized() : Vec2(0, 1);
            }
            if (en.shape == SketchShape::Point) {
                return Vec2(1, 1).normalized();
            }
            const Vec2 m = mid(en) - s.point(en.points[0]);
            return m.norm() > 0.0 ? m.normalized() : Vec2(0, 1);
        };
        for (const SketchConstraint& c : s.constraints) {
            const SketchEntity* a = s.find(c.refs[0]);
            if (!a) {
                continue;
            }
            Label l;
            l.id = c.id;
            QPointF at;
            if (document::isDimension(c.kind)) {
                l.text = e_.dimensionText(c);
                Vec2 p = mid(*a);
                Vec2 q = p;
                if (const SketchEntity* b = s.find(c.refs[1])) {
                    const Vec2 pb = mid(*b);
                    if (c.kind == K::Angle) {
                        q = p;
                        p = 0.5 * (p + pb);
                    } else if (b->shape == SketchShape::Line && a->shape == SketchShape::Point) {
                        const Vec2 l0 = s.point(b->points[0]);
                        const Vec2 d = s.point(b->points[1]) - l0;
                        q = d.norm() > 0.0 ? l0 + (a->at - l0).dot(d) / d.squaredNorm() * d : l0;
                        l.from = toScreen(p);
                        l.to = toScreen(q);
                        p = 0.5 * (p + q);
                    } else {
                        q = pb;
                        l.from = toScreen(p);
                        l.to = toScreen(q);
                        p = 0.5 * (p + q);
                    }
                }
                at = toScreen(p);
                const Vec2 n = normalOf(*a);
                at += QPointF(n.x() * 14.0, -n.y() * 14.0);
            } else {
                l.text = glyph(c.kind);
                const int k = stacked[a->id]++;
                const Vec2 n = normalOf(*a);
                at = toScreen(mid(*a)) + QPointF(n.x() * 14.0, -n.y() * 14.0) +
                     QPointF(n.y() * 14.0 * k, n.x() * 14.0 * k);
            }
            const QSizeF size = fm.size(0, l.text) + QSizeF(6.0, 2.0);
            l.box = QRectF(at - QPointF(size.width() / 2.0, size.height() / 2.0), size);
            out.push_back(l);
        }
        return out;
    }

protected:
    void resizeEvent(QResizeEvent*) override {
        if (!fitted_ && width() > 0) {
            fitted_ = true;
            fit();
        }
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPalette pal = palette();
        p.fillRect(rect(), pal.color(QPalette::Base));
        const bool dark = pal.color(QPalette::Base).lightness() < 128;
        const QColor text = pal.color(QPalette::Text);
        const QColor faint = dark ? QColor(255, 255, 255, 28) : QColor(0, 0, 0, 22);
        const QColor free(40, 120, 230);
        const QColor chosen(240, 140, 30);
        const QColor wrong(220, 50, 50);
        const Sketch& s = e_.sketch_;

        // Grid: lines every 1, 10 or 100... mm, at least 12 px apart.
        double step = 1.0;
        while (step * scale_ < 12.0) {
            step *= 10.0;
        }
        p.setPen(QPen(faint, 1.0));
        const Vec2 lo = toSketch(QPointF(0, height()));
        const Vec2 hi = toSketch(QPointF(width(), 0));
        for (double x = std::floor(lo.x() / step) * step; x <= hi.x(); x += step) {
            p.drawLine(toScreen({x, lo.y()}), toScreen({x, hi.y()}));
        }
        for (double y = std::floor(lo.y() / step) * step; y <= hi.y(); y += step) {
            p.drawLine(toScreen({lo.x(), y}), toScreen({hi.x(), y}));
        }
        // The plane's axes.
        p.setPen(QPen(QColor(210, 60, 60), 1.5));
        p.drawLine(toScreen({0, 0}), toScreen({30.0 / scale_ * 2.0, 0}));
        p.setPen(QPen(QColor(60, 170, 60), 1.5));
        p.drawLine(toScreen({0, 0}), toScreen({0, 30.0 / scale_ * 2.0}));

        // The reference.
        p.setPen(QPen(dark ? QColor(150, 150, 150) : QColor(140, 140, 140), 1.0, Qt::DashLine));
        for (const geom2d::Polyline& line : e_.reference_) {
            QPolygonF poly;
            for (const Vec2& q : line.discretize(0.5 / scale_)) {
                poly << toScreen(q);
            }
            if (line.isClosed() && !poly.isEmpty()) {
                poly << poly.front();
            }
            p.drawPolyline(poly);
        }

        // The closed profiles: the machining boundary.
        const document::SketchProfiles profiles = document::sketchProfiles(s, 1e-6);
        QPainterPath shaded;
        shaded.setFillRule(Qt::OddEvenFill);
        const auto addLoop = [&](const geom2d::Polyline& loop) {
            QPolygonF poly;
            for (const Vec2& q : loop.discretize(0.5 / scale_)) {
                poly << toScreen(q);
            }
            shaded.addPolygon(poly);
            shaded.closeSubpath();
        };
        for (const geom2d::Region& r : profiles.regions) {
            addLoop(r.outer);
            for (const geom2d::Polyline& h : r.holes) {
                addLoop(h);
            }
        }
        p.fillPath(shaded, QColor(60, 170, 90, dark ? 50 : 40));

        const std::set<int> freeSet(e_.status_.freeEntities.begin(), e_.status_.freeEntities.end());
        std::set<int> wrongEntities;
        const std::set<int> wrongConstraints(e_.status_.conflicting.begin(),
                                             e_.status_.conflicting.end());
        for (const SketchConstraint& c : s.constraints) {
            if (wrongConstraints.count(c.id)) {
                for (const int r : c.refs) {
                    wrongEntities.insert(r);
                }
            }
        }
        const auto colourOf = [&](const SketchEntity& en) {
            if (std::find(e_.selected_.begin(), e_.selected_.end(), en.id) != e_.selected_.end()) {
                return chosen;
            }
            if (wrongEntities.count(en.id)) {
                return wrong;
            }
            return freeSet.count(en.id) ? free : text;
        };
        for (const SketchEntity& en : s.entities) {
            if (en.shape == SketchShape::Point) {
                continue;
            }
            QPen pen(colourOf(en), 2.0);
            if (en.construction) {
                pen.setStyle(Qt::DashLine);
                pen.setWidthF(1.2);
            }
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            if (en.shape == SketchShape::Line) {
                p.drawLine(toScreen(s.point(en.points[0])), toScreen(s.point(en.points[1])));
            } else if (en.shape == SketchShape::Circle) {
                const QPointF c = toScreen(s.point(en.points[0]));
                p.drawEllipse(c, en.radius * scale_, en.radius * scale_);
            } else {
                const Vec2 c = s.point(en.points[0]);
                const Vec2 a = s.point(en.points[1]) - c;
                const double r = a.norm() * scale_;
                const double start = std::atan2(a.y(), a.x()) * 180.0 / std::numbers::pi;
                const double sweep =
                    sweepOf(a, s.point(en.points[2]) - c) * 180.0 / std::numbers::pi;
                const QPointF cs = toScreen(c);
                p.drawArc(QRectF(cs.x() - r, cs.y() - r, 2 * r, 2 * r),
                          static_cast<int>(std::lround(start * 16.0)),
                          static_cast<int>(std::lround(sweep * 16.0)));
            }
        }
        for (const SketchEntity& en : s.entities) {
            if (en.shape != SketchShape::Point) {
                continue;
            }
            p.setPen(Qt::NoPen);
            p.setBrush(colourOf(en));
            p.drawEllipse(toScreen(en.at), 3.2, 3.2);
        }

        // Constraints.
        for (const Label& l : labels()) {
            const bool isWrong = wrongConstraints.count(l.id) > 0;
            const bool isChosen = e_.selectedConstraints_.count(l.id) > 0;
            const QColor c = isChosen ? chosen : isWrong ? wrong : text;
            if (l.from != l.to) {
                p.setPen(QPen(c, 0.8, Qt::DotLine));
                p.drawLine(l.from, l.to);
            }
            p.setPen(Qt::NoPen);
            p.setBrush(dark ? QColor(40, 40, 40, 200) : QColor(255, 255, 255, 210));
            p.drawRoundedRect(l.box, 3, 3);
            p.setPen(c);
            p.drawText(l.box, Qt::AlignCenter, l.text);
        }

        // What is being drawn.
        if (!e_.clicks_.empty() || e_.chainFrom_) {
            p.setPen(QPen(chosen, 1.4, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            const Vec2 c = e_.snap(e_.cursor_).at;
            const auto at = [&](const SketchEditor::Snap& sn) {
                return sn.point ? s.point(*sn.point) : sn.at;
            };
            switch (e_.tool_) {
            case SketchEditor::Tool::Line:
                if (e_.chainFrom_) {
                    p.drawLine(toScreen(s.point(*e_.chainFrom_)), toScreen(c));
                }
                break;
            case SketchEditor::Tool::Rectangle: {
                const Vec2 a = at(e_.clicks_.front());
                p.drawPolygon(QPolygonF({toScreen(a), toScreen({c.x(), a.y()}), toScreen(c),
                                         toScreen({a.x(), c.y()})}));
                break;
            }
            case SketchEditor::Tool::Circle: {
                const Vec2 a = at(e_.clicks_.front());
                const double r = (c - a).norm() * scale_;
                p.drawEllipse(toScreen(a), r, r);
                break;
            }
            case SketchEditor::Tool::Arc: {
                const Vec2 centre = at(e_.clicks_.front());
                if (e_.clicks_.size() == 1) {
                    p.drawLine(toScreen(centre), toScreen(c));
                } else {
                    const Vec2 a = at(e_.clicks_[1]) - centre;
                    const double r = a.norm() * scale_;
                    const QPointF cs = toScreen(centre);
                    p.drawArc(QRectF(cs.x() - r, cs.y() - r, 2 * r, 2 * r),
                              static_cast<int>(std::lround(std::atan2(a.y(), a.x()) * 180.0 /
                                                           std::numbers::pi * 16.0)),
                              static_cast<int>(std::lround(sweepOf(a, c - centre) * 180.0 /
                                                           std::numbers::pi * 16.0)));
                }
                break;
            }
            default:
                break;
            }
        }
        // The snap under the cursor.
        if (e_.tool_ != SketchEditor::Tool::Select || e_.dragging_) {
            const SketchEditor::Snap sn = e_.snap(e_.cursor_);
            if (sn.point || (sn.at - e_.cursor_).norm() > 0.0) {
                p.setPen(QPen(chosen, 1.5));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(toScreen(sn.point ? s.point(*sn.point) : sn.at), 6.0, 6.0);
            }
        }
    }

    void mousePressEvent(QMouseEvent* ev) override {
        setFocus();
        if (ev->button() == Qt::MiddleButton ||
            (ev->button() == Qt::RightButton && e_.tool_ == SketchEditor::Tool::Select)) {
            panFrom_ = ev->position();
            return;
        }
        e_.press(toSketch(ev->position()), (ev->modifiers() & Qt::ShiftModifier) != 0,
                 ev->button() == Qt::RightButton);
        update();
    }
    void mouseMoveEvent(QMouseEvent* ev) override {
        if (panFrom_) {
            const QPointF d = ev->position() - *panFrom_;
            centre_ -= Vec2(d.x(), -d.y()) / scale_;
            panFrom_ = ev->position();
            update();
            return;
        }
        e_.move(toSketch(ev->position()));
        update();
    }
    void mouseReleaseEvent(QMouseEvent* ev) override {
        if (panFrom_) {
            panFrom_.reset();
            return;
        }
        e_.release(toSketch(ev->position()));
        update();
    }
    void mouseDoubleClickEvent(QMouseEvent* ev) override {
        if (ev->button() == Qt::LeftButton) {
            e_.doubleClick(toSketch(ev->position()));
            update();
        }
    }
    void wheelEvent(QWheelEvent* ev) override {
        const Vec2 before = toSketch(ev->position());
        scale_ *= std::pow(1.0015, ev->angleDelta().y());
        scale_ = std::clamp(scale_, 1e-3, 1e4);
        const Vec2 after = toSketch(ev->position());
        centre_ += before - after;
        update();
    }

private:
    SketchEditor& e_;
    Vec2 centre_ = Vec2::Zero();
    double scale_ = 4.0; ///< Pixels per mm.
    bool fitted_ = false;
    std::optional<QPointF> panFrom_;
};

SketchEditor::SketchEditor(Sketch sketch, LengthUnit unit, std::vector<geom2d::Polyline> reference,
                           QWidget* parent)
    : QWidget(parent), sketch_(std::move(sketch)), unit_(unit), reference_(std::move(reference)) {
    setObjectName(QStringLiteral("sketchEditor"));
    try {
        status_ = document::solveSketch(sketch_);
    } catch (const Error&) {
        // Broken references cannot come from a valid project; shown as they are.
    }
    history_ = {sketch_};

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    bar_ = new QToolBar(this);
    bar_->setObjectName(QStringLiteral("sketchTools"));
    bar_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    layout->addWidget(bar_);
    canvas_ = new SketchCanvas(*this);
    layout->addWidget(canvas_, 1);
    auto* foot = new QHBoxLayout();
    foot->setContentsMargins(8, 4, 8, 4);
    statusLine_ = new QLabel(this);
    statusLine_->setObjectName(QStringLiteral("sketchStatus"));
    statusLine_->setTextFormat(Qt::PlainText);
    foot->addWidget(statusLine_, 1);
    auto* cancel = new QPushButton(tr("Cancel"), this);
    auto* finish = new QPushButton(tr("Finish Sketch"), this);
    finish->setObjectName(QStringLiteral("finishSketch"));
    finish->setDefault(true);
    connect(cancel, &QPushButton::clicked, this, [this] { emit finished(false); });
    connect(finish, &QPushButton::clicked, this, [this] { emit finished(true); });
    foot->addWidget(cancel);
    foot->addWidget(finish);
    layout->addLayout(foot);

    const auto toolAction = [&](Tool tool, const QString& text, const QString& key,
                                const QString& tip) {
        QAction* a = bar_->addAction(text);
        a->setCheckable(true);
        a->setShortcut(QKeySequence(key));
        a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        a->setToolTip(QStringLiteral("%1 (%2)").arg(tip, key));
        connect(a, &QAction::triggered, this, [this, tool] { setTool(tool); });
        toolActions_.push_back({tool, a});
        addAction(a);
    };
    toolAction(Tool::Select, tr("Select"), QStringLiteral("S"),
               tr("Select entities and constraints; drag points"));
    toolAction(Tool::Line, tr("Line"), QStringLiteral("L"),
               tr("Lines from click to click; Esc or a right click ends the chain"));
    toolAction(Tool::Rectangle, tr("Rectangle"), QStringLiteral("R"),
               tr("A rectangle from two corners"));
    toolAction(Tool::Circle, tr("Circle"), QStringLiteral("C"),
               tr("A circle from its centre and a point on it"));
    toolAction(Tool::Arc, tr("Arc"), QStringLiteral("A"),
               tr("An arc from its centre, start and end, counter-clockwise"));
    toolAction(Tool::Point, tr("Point"), QStringLiteral("P"), tr("A point"));
    bar_->addSeparator();

    const auto relation = [&](K kind, const QString& text, const QString& key, const QString& tip) {
        QAction* a = bar_->addAction(text);
        if (!key.isEmpty()) {
            a->setShortcut(QKeySequence(key));
            a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
            addAction(a);
        }
        a->setToolTip(key.isEmpty() ? tip : QStringLiteral("%1 (%2)").arg(tip, key));
        connect(a, &QAction::triggered, this, [this, kind] { addRelation(kind); });
    };
    relation(K::Coincident, tr("Coincident"), {}, tr("Two points at one place"));
    relation(K::Horizontal, tr("Horizontal"), QStringLiteral("H"),
             tr("A line, or two points, level"));
    relation(K::Vertical, tr("Vertical"), QStringLiteral("V"),
             tr("A line, or two points, upright"));
    relation(K::Parallel, tr("Parallel"), {}, tr("Two lines parallel"));
    relation(K::Perpendicular, tr("Perpendicular"), {}, tr("Two lines at a right angle"));
    relation(K::Equal, tr("Equal"), QStringLiteral("E"),
             tr("Two lines of one length, or circles and arcs of one radius"));
    relation(K::Tangent, tr("Tangent"), QStringLiteral("T"),
             tr("A line and a circle or arc, or two circles or arcs, tangent"));
    relation(K::Concentric, tr("Concentric"), {}, tr("Two circles or arcs on one centre"));
    relation(K::Midpoint, tr("Midpoint"), {}, tr("A point at the middle of a line"));
    relation(K::PointOnLine, tr("On"), {}, tr("A point on a line, circle or arc"));
    relation(K::Symmetric, tr("Symmetric"), {}, tr("Two points symmetric about a line"));
    relation(K::Fix, tr("Fix"), QStringLiteral("F"), tr("A point held where it is"));
    bar_->addSeparator();
    auto* dimension = new QToolButton(bar_);
    dimension->setText(tr("Dimension"));
    dimension->setToolTip(tr("A length, diameter, radius, distance or angle of the selection (D)"));
    dimension->setPopupMode(QToolButton::MenuButtonPopup);
    auto* dims = new QMenu(dimension);
    dims->addAction(tr("Horizontal distance"), this,
                    [this] { addDimension(K::HorizontalDistance); });
    dims->addAction(tr("Vertical distance"), this, [this] { addDimension(K::VerticalDistance); });
    dims->addAction(tr("Radius"), this, [this] { addDimension(K::Radius); });
    dims->addAction(tr("Diameter"), this, [this] { addDimension(K::Diameter); });
    dimension->setMenu(dims);
    connect(dimension, &QToolButton::clicked, this, [this] { addDimension(); });
    bar_->addWidget(dimension);
    auto* dimKey = new QAction(this);
    dimKey->setShortcut(QKeySequence(QStringLiteral("D")));
    dimKey->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(dimKey, &QAction::triggered, this, [this] { addDimension(); });
    addAction(dimKey);
    bar_->addSeparator();
    QAction* construction = bar_->addAction(tr("Construction"));
    construction->setShortcut(QKeySequence(QStringLiteral("G")));
    construction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    construction->setToolTip(
        tr("Make the selected shapes construction geometry, or back (G): they help constrain "
           "and are not part of the boundary"));
    connect(construction, &QAction::triggered, this, &SketchEditor::toggleConstruction);
    addAction(construction);
    QAction* remove = bar_->addAction(tr("Delete"));
    remove->setShortcut(QKeySequence::Delete);
    remove->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(remove, &QAction::triggered, this, &SketchEditor::deleteSelection);
    addAction(remove);
    QAction* fit = bar_->addAction(tr("Fit"));
    connect(fit, &QAction::triggered, this, [this] { canvas_->fit(); });

    setTool(Tool::Select);
    showStatus();
}

void SketchEditor::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        if (!clicks_.empty() || chainFrom_) {
            cancelDrawing();
        } else {
            setTool(Tool::Select);
            selected_.clear();
            selectedConstraints_.clear();
        }
        canvas_->update();
        return;
    }
    QWidget::keyPressEvent(event);
}

void SketchEditor::commit(Sketch next) {
    try {
        status_ = document::solveSketch(next);
    } catch (const Error& e) {
        say(QString::fromUtf8(e.what()));
        return;
    }
    sketch_ = std::move(next);
    history_.resize(at_ + 1);
    history_.push_back(sketch_);
    at_ = history_.size() - 1;
    // Drop what no longer exists from the selection.
    std::erase_if(selected_, [&](int id) { return !sketch_.find(id); });
    std::erase_if(selectedConstraints_, [&](int id) { return !sketch_.findConstraint(id); });
    showStatus();
    canvas_->update();
    emit historyChanged();
}

void SketchEditor::undo() {
    if (!canUndo()) {
        return;
    }
    cancelDrawing();
    sketch_ = history_[--at_];
    status_ = document::solveSketch(sketch_);
    selected_.clear();
    selectedConstraints_.clear();
    showStatus();
    canvas_->update();
    emit historyChanged();
}

void SketchEditor::redo() {
    if (!canRedo()) {
        return;
    }
    cancelDrawing();
    sketch_ = history_[++at_];
    status_ = document::solveSketch(sketch_);
    showStatus();
    canvas_->update();
    emit historyChanged();
}

void SketchEditor::setTool(Tool tool) {
    cancelDrawing();
    tool_ = tool;
    for (const auto& [t, a] : toolActions_) {
        a->setChecked(t == tool);
    }
    canvas_->setCursor(tool == Tool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    message_.clear();
    showStatus();
}

void SketchEditor::cancelDrawing() {
    clicks_.clear();
    chainFrom_.reset();
    chainStart_.reset();
}

void SketchEditor::say(const QString& text) {
    message_ = text;
    showStatus();
}

void SketchEditor::showStatus() {
    QString text;
    if (!status_.conflicting.empty()) {
        text = tr("Over-constrained: %n constraint(s) conflict (red)", "",
                  static_cast<int>(status_.conflicting.size()));
    } else if (!status_.redundant.empty()) {
        text = tr("Over-constrained: %n constraint(s) add nothing", "",
                  static_cast<int>(status_.redundant.size()));
    } else if (status_.dof == 0) {
        text = tr("Fully constrained");
    } else {
        text = tr("%n degree(s) of freedom (blue can still move)", "", status_.dof);
    }
    const document::SketchProfiles profiles = document::sketchProfiles(sketch_, 1e-6);
    text += QStringLiteral(" · ") +
            tr("%n closed profile(s)", "", static_cast<int>(profiles.regions.size()));
    if (!profiles.openEnds.empty()) {
        text += QStringLiteral(" · ") +
                tr("%n open chain(s)", "", static_cast<int>(profiles.openEnds.size() / 2));
    }
    if (!message_.isEmpty()) {
        text += QStringLiteral(" · ") + message_;
    }
    statusLine_->setText(text);
}

double SketchEditor::pickRadius() const {
    return kPickPixels / canvas_->scale();
}

std::optional<int> SketchEditor::pointNear(const Vec2& at, int except) const {
    std::optional<int> best;
    double bestD = pickRadius();
    for (const SketchEntity& e : sketch_.entities) {
        if (e.shape == SketchShape::Point && e.id != except) {
            const double d = (e.at - at).norm();
            if (d <= bestD) {
                bestD = d;
                best = e.id;
            }
        }
    }
    return best;
}

std::optional<int> SketchEditor::shapeNear(const Vec2& at) const {
    std::optional<int> best;
    double bestD = pickRadius();
    for (const SketchEntity& e : sketch_.entities) {
        double d = 1e300;
        if (e.shape == SketchShape::Line) {
            d = segmentDistance(at, sketch_.point(e.points[0]), sketch_.point(e.points[1]));
        } else if (e.shape == SketchShape::Circle) {
            d = std::abs((at - sketch_.point(e.points[0])).norm() - e.radius);
        } else if (e.shape == SketchShape::Arc) {
            const Vec2 c = sketch_.point(e.points[0]);
            const Vec2 a = sketch_.point(e.points[1]) - c;
            if (sweepOf(a, at - c) <= sweepOf(a, sketch_.point(e.points[2]) - c)) {
                d = std::abs((at - c).norm() - a.norm());
            }
        }
        if (d <= bestD) {
            bestD = d;
            best = e.id;
        }
    }
    return best;
}

std::optional<Vec2> SketchEditor::referenceVertexNear(const Vec2& at) const {
    std::optional<Vec2> best;
    double bestD = pickRadius();
    for (const geom2d::Polyline& line : reference_) {
        for (const geom2d::Vertex& v : line.vertices()) {
            const double d = (v.p - at).norm();
            if (d <= bestD) {
                bestD = d;
                best = v.p;
            }
        }
    }
    return best;
}

SketchEditor::Snap SketchEditor::snap(const Vec2& at) const {
    Snap s;
    s.at = at;
    if (const auto p = pointNear(at, dragging_.value_or(0))) {
        s.point = p;
        s.at = sketch_.point(*p);
    } else if (const auto v = referenceVertexNear(at)) {
        s.at = *v;
    } else if (at.norm() <= pickRadius()) {
        s.at = Vec2::Zero(); // the plane's origin
    }
    return s;
}

int SketchEditor::pointFor(Sketch& s, const Snap& snap) {
    if (snap.point && s.find(*snap.point)) {
        return *snap.point;
    }
    SketchEntity p;
    p.id = s.nextId();
    p.shape = SketchShape::Point;
    p.at = snap.at;
    s.entities.push_back(p);
    return p.id;
}

namespace {

int addShape(Sketch& s, SketchShape shape, std::array<int, 3> points, double radius = 0.0) {
    SketchEntity e;
    e.id = s.nextId();
    e.shape = shape;
    e.points = points;
    e.radius = radius;
    s.entities.push_back(e);
    return e.id;
}

int addConstraint(Sketch& s, K kind, std::array<int, 3> refs, double value = 0.0) {
    SketchConstraint c;
    c.id = s.nextId();
    c.kind = kind;
    c.refs = refs;
    c.value = value;
    if (kind == K::Fix) {
        c.at = s.point(refs[0]);
    }
    s.constraints.push_back(c);
    return c.id;
}

/// A line drawn nearly level or upright gets that relation.
void levelLine(Sketch& s, int line) {
    const SketchEntity& e = *s.find(line);
    const Vec2 d = s.point(e.points[1]) - s.point(e.points[0]);
    if (d.norm() <= 0.0) {
        return;
    }
    const double angle = std::atan2(std::abs(d.y()), std::abs(d.x()));
    if (angle < kAutoLevel) {
        addConstraint(s, K::Horizontal, {line, 0, 0});
    } else if (angle > std::numbers::pi / 2.0 - kAutoLevel) {
        addConstraint(s, K::Vertical, {line, 0, 0});
    }
}

} // namespace

void SketchEditor::press(const Vec2& at, bool shift, bool right) {
    cursor_ = at;
    if (right) {
        if (tool_ == Tool::Line) {
            cancelDrawing();
        }
        return;
    }
    const Snap sn = snap(at);
    switch (tool_) {
    case Tool::Select: {
        if (const auto p = pointNear(at)) {
            if (!shift) {
                selectedConstraints_.clear();
                if (std::find(selected_.begin(), selected_.end(), *p) == selected_.end()) {
                    selected_.clear();
                }
            }
            if (std::find(selected_.begin(), selected_.end(), *p) == selected_.end()) {
                selected_.push_back(*p);
            }
            dragging_ = p;
            dragMoved_ = false;
            return;
        }
        const QPointF screen = canvas_->toScreen(at);
        for (const SketchCanvas::Label& l : canvas_->labels()) {
            if (l.box.contains(screen)) {
                if (!shift) {
                    selected_.clear();
                    selectedConstraints_.clear();
                }
                selectedConstraints_.insert(l.id);
                return;
            }
        }
        if (const auto e = shapeNear(at)) {
            if (!shift) {
                selected_.clear();
                selectedConstraints_.clear();
            }
            const auto it = std::find(selected_.begin(), selected_.end(), *e);
            if (it == selected_.end()) {
                selected_.push_back(*e);
            } else {
                selected_.erase(it);
            }
            return;
        }
        if (!shift) {
            selected_.clear();
            selectedConstraints_.clear();
        }
        return;
    }
    case Tool::Point: {
        if (sn.point) {
            return;
        }
        Sketch next = sketch_;
        (void)pointFor(next, sn);
        commit(std::move(next));
        return;
    }
    case Tool::Line: {
        Sketch next = sketch_;
        const int p = pointFor(next, sn);
        if (!chainFrom_) {
            chainFrom_ = p;
            chainStart_ = p;
            if (!sn.point) {
                commit(std::move(next)); // the chain's first point
            }
            return;
        }
        if (p == *chainFrom_) {
            return;
        }
        const int line = addShape(next, SketchShape::Line, {*chainFrom_, p, 0});
        levelLine(next, line);
        const bool closed = chainStart_ && p == *chainStart_;
        commit(std::move(next));
        chainFrom_ = p;
        if (closed) {
            cancelDrawing();
        }
        return;
    }
    case Tool::Rectangle:
    case Tool::Circle:
        if (clicks_.empty()) {
            clicks_.push_back(sn);
            return;
        }
        {
            Sketch next = sketch_;
            const int a = pointFor(next, clicks_.front());
            const Vec2 pa = next.point(a);
            if (tool_ == Tool::Circle) {
                const double r = (sn.at - pa).norm();
                if (r <= 0.0) {
                    return;
                }
                addShape(next, SketchShape::Circle, {a, 0, 0}, r);
            } else {
                const Vec2 pc = sn.point ? sketch_.point(*sn.point) : sn.at;
                if (std::abs(pc.x() - pa.x()) <= 0.0 || std::abs(pc.y() - pa.y()) <= 0.0) {
                    return;
                }
                const int c = pointFor(next, sn);
                const int b = pointFor(next, Snap{std::nullopt, Vec2(pc.x(), pa.y())});
                const int d = pointFor(next, Snap{std::nullopt, Vec2(pa.x(), pc.y())});
                const int l1 = addShape(next, SketchShape::Line, {a, b, 0});
                const int l2 = addShape(next, SketchShape::Line, {b, c, 0});
                const int l3 = addShape(next, SketchShape::Line, {c, d, 0});
                const int l4 = addShape(next, SketchShape::Line, {d, a, 0});
                addConstraint(next, K::Horizontal, {l1, 0, 0});
                addConstraint(next, K::Vertical, {l2, 0, 0});
                addConstraint(next, K::Horizontal, {l3, 0, 0});
                addConstraint(next, K::Vertical, {l4, 0, 0});
            }
            clicks_.clear();
            commit(std::move(next));
        }
        return;
    case Tool::Arc:
        if (clicks_.size() < 2) {
            if (clicks_.size() == 1 && (sn.at - clicks_.front().at).norm() <= 0.0) {
                return;
            }
            clicks_.push_back(sn);
            return;
        }
        {
            Sketch next = sketch_;
            const int c = pointFor(next, clicks_[0]);
            const int s = pointFor(next, clicks_[1]);
            const Vec2 pc = next.point(c);
            const double r = (next.point(s) - pc).norm();
            Vec2 dir = (sn.point ? sketch_.point(*sn.point) : sn.at) - pc;
            if (dir.norm() <= 0.0 || r <= 0.0) {
                return;
            }
            // The end on the arc's circle, towards the click (or the point clicked).
            const int e = sn.point && std::abs(dir.norm() - r) <= pickRadius()
                              ? pointFor(next, sn)
                              : pointFor(next, Snap{std::nullopt, pc + r * dir.normalized()});
            if (e == s) {
                return;
            }
            addShape(next, SketchShape::Arc, {c, s, e});
            clicks_.clear();
            commit(std::move(next));
        }
        return;
    }
}

void SketchEditor::move(const Vec2& at) {
    cursor_ = at;
    if (!dragging_) {
        return;
    }
    SketchEntity* p = sketch_.find(*dragging_);
    if (!p) {
        dragging_.reset();
        return;
    }
    dragMoved_ = true;
    p->at = at;
    try {
        status_ = document::solveSketch(sketch_, {*dragging_});
    } catch (const Error&) {
    }
    showStatus();
}

void SketchEditor::release(const Vec2& at) {
    cursor_ = at;
    if (dragging_ && dragMoved_) {
        Sketch next = sketch_;
        sketch_ = history_[at_]; // commit() takes the step from where the drag began
        commit(std::move(next));
    }
    dragging_.reset();
    dragMoved_ = false;
}

void SketchEditor::doubleClick(const Vec2& at) {
    const QPointF screen = canvas_->toScreen(at);
    for (const SketchCanvas::Label& l : canvas_->labels()) {
        if (l.box.contains(screen)) {
            if (const SketchConstraint* c = sketch_.findConstraint(l.id);
                c && document::isDimension(c->kind)) {
                editDimension(l.id);
            }
            return;
        }
    }
}

void SketchEditor::deleteSelection() {
    if (selected_.empty() && selectedConstraints_.empty()) {
        return;
    }
    Sketch next = sketch_;
    std::set<int> gone(selected_.begin(), selected_.end());
    // A point taken away takes the shapes made of it.
    for (const SketchEntity& e : next.entities) {
        for (const int p : e.points) {
            if (p != 0 && gone.count(p)) {
                gone.insert(e.id);
            }
        }
    }
    // A shape taken away takes its points no other shape uses.
    std::set<int> used;
    for (const SketchEntity& e : next.entities) {
        if (!gone.count(e.id)) {
            for (const int p : e.points) {
                used.insert(p);
            }
        }
    }
    for (const SketchEntity& e : next.entities) {
        if (gone.count(e.id) && e.shape != SketchShape::Point) {
            for (const int p : e.points) {
                if (p != 0 && !used.count(p)) {
                    gone.insert(p);
                }
            }
        }
    }
    std::erase_if(next.entities, [&](const SketchEntity& e) { return gone.count(e.id) > 0; });
    std::erase_if(next.constraints, [&](const SketchConstraint& c) {
        return selectedConstraints_.count(c.id) > 0 ||
               std::any_of(c.refs.begin(), c.refs.end(),
                           [&](int r) { return r != 0 && gone.count(r) > 0; });
    });
    selected_.clear();
    selectedConstraints_.clear();
    commit(std::move(next));
}

void SketchEditor::toggleConstruction() {
    Sketch next = sketch_;
    bool any = false;
    for (const int id : selected_) {
        SketchEntity* e = next.find(id);
        if (e && e->shape != SketchShape::Point) {
            e->construction = !e->construction;
            any = true;
        }
    }
    if (!any) {
        say(tr("Select the lines, circles or arcs to make construction geometry"));
        return;
    }
    commit(std::move(next));
}

void SketchEditor::addRelation(K kind) {
    std::vector<const SketchEntity*> sel;
    for (const int id : selected_) {
        if (const SketchEntity* e = sketch_.find(id)) {
            sel.push_back(e);
        }
    }
    const auto is = [](const SketchEntity* e, std::initializer_list<SketchShape> shapes) {
        return std::find(shapes.begin(), shapes.end(), e->shape) != shapes.end();
    };
    constexpr auto P = SketchShape::Point;
    constexpr auto L = SketchShape::Line;
    constexpr auto C = SketchShape::Circle;
    constexpr auto A = SketchShape::Arc;
    std::optional<std::array<int, 3>> refs;
    QString need;
    const auto two = [&](std::initializer_list<SketchShape> first,
                         std::initializer_list<SketchShape> second) {
        if (sel.size() != 2) {
            return false;
        }
        if (is(sel[0], first) && is(sel[1], second)) {
            refs = std::array<int, 3>{sel[0]->id, sel[1]->id, 0};
            return true;
        }
        if (is(sel[1], first) && is(sel[0], second)) {
            refs = std::array<int, 3>{sel[1]->id, sel[0]->id, 0};
            return true;
        }
        return false;
    };
    switch (kind) {
    case K::Coincident:
        two({P}, {P});
        need = tr("Select two points");
        break;
    case K::Horizontal:
    case K::Vertical:
        if (sel.size() == 1 && sel[0]->shape == L) {
            refs = std::array<int, 3>{sel[0]->id, 0, 0};
        } else {
            two({P}, {P});
        }
        need = tr("Select a line, or two points");
        break;
    case K::Parallel:
    case K::Perpendicular:
        two({L}, {L});
        need = tr("Select two lines");
        break;
    case K::Equal:
        if (!two({L}, {L})) {
            two({C, A}, {C, A});
        }
        need = tr("Select two lines, or two circles or arcs");
        break;
    case K::Tangent:
        if (!two({L}, {C, A})) {
            two({C, A}, {C, A});
        }
        need = tr("Select a line and a circle or arc, or two circles or arcs");
        break;
    case K::Concentric:
        two({C, A}, {C, A});
        need = tr("Select two circles or arcs");
        break;
    case K::Midpoint:
        two({P}, {L});
        need = tr("Select a point and a line");
        break;
    case K::PointOnLine:
        if (two({P}, {L})) {
            kind = K::PointOnLine;
        } else if (two({P}, {C, A})) {
            kind = K::PointOnCircle;
        }
        need = tr("Select a point and a line, circle or arc");
        break;
    case K::Symmetric:
        if (sel.size() == 3) {
            std::vector<int> points;
            int line = 0;
            for (const SketchEntity* e : sel) {
                if (e->shape == P) {
                    points.push_back(e->id);
                } else if (e->shape == L) {
                    line = e->id;
                }
            }
            if (points.size() == 2 && line != 0) {
                refs = std::array<int, 3>{points[0], points[1], line};
            }
        }
        need = tr("Select two points and a line");
        break;
    case K::Fix:
        if (sel.size() == 1 && sel[0]->shape == P) {
            refs = std::array<int, 3>{sel[0]->id, 0, 0};
        }
        need = tr("Select a point");
        break;
    default:
        break;
    }
    if (!refs) {
        say(need);
        return;
    }
    Sketch next = sketch_;
    addConstraint(next, kind, *refs);
    message_.clear();
    commit(std::move(next));
}

double SketchEditor::measure(K kind, const std::array<int, 3>& refs) const {
    const SketchEntity* a = sketch_.find(refs[0]);
    const SketchEntity* b = refs[1] ? sketch_.find(refs[1]) : nullptr;
    // Returns a Vec2: left to deduce, this returns an Eigen expression that refers to the two
    // temporaries, gone when it is evaluated.
    const auto lineDir = [&](const SketchEntity* l) -> Vec2 {
        return sketch_.point(l->points[1]) - sketch_.point(l->points[0]);
    };
    switch (kind) {
    case K::Length:
        return lineDir(a).norm();
    case K::Radius:
    case K::Diameter: {
        const double r = a->shape == SketchShape::Circle
                             ? a->radius
                             : (sketch_.point(a->points[1]) - sketch_.point(a->points[0])).norm();
        return kind == K::Diameter ? 2.0 * r : r;
    }
    case K::HorizontalDistance:
        return std::abs(b->at.x() - a->at.x());
    case K::VerticalDistance:
        return std::abs(b->at.y() - a->at.y());
    case K::Angle: {
        const Vec2 u = lineDir(a);
        const Vec2 v = lineDir(b);
        return std::abs(std::atan2(cross(u, v), u.dot(v)));
    }
    case K::Distance:
        if (b->shape == SketchShape::Point) {
            return (b->at - a->at).norm();
        }
        if (a->shape == SketchShape::Point) {
            const Vec2 d = lineDir(b);
            return d.norm() > 0.0
                       ? std::abs(cross(d, a->at - sketch_.point(b->points[0]))) / d.norm()
                       : 0.0;
        }
        {
            const Vec2 d = lineDir(a);
            return d.norm() > 0.0 ? std::abs(cross(d, sketch_.point(b->points[0]) -
                                                          sketch_.point(a->points[0]))) /
                                        d.norm()
                                  : 0.0;
        }
    default:
        return 0.0;
    }
}

QString SketchEditor::dimensionText(const SketchConstraint& c) const {
    switch (c.kind) {
    case K::Angle:
        return QStringLiteral("%1°").arg(c.value * 180.0 / std::numbers::pi, 0, 'g', 6);
    case K::Radius:
        return QStringLiteral("R") + formatLength(c.value, unit_, false);
    case K::Diameter:
        return QStringLiteral("⌀") + formatLength(c.value, unit_, false);
    default:
        return formatLength(c.value, unit_, false);
    }
}

void SketchEditor::addDimension(std::optional<K> kind, std::optional<double> value) {
    std::vector<const SketchEntity*> sel;
    for (const int id : selected_) {
        if (const SketchEntity* e = sketch_.find(id)) {
            sel.push_back(e);
        }
    }
    std::optional<std::array<int, 3>> refs;
    K k = kind.value_or(K::Distance);
    const auto shapeOf = [&](std::size_t i) {
        return sel[i]->shape;
    };
    if (sel.size() == 1) {
        if (shapeOf(0) == SketchShape::Line && !kind) {
            k = K::Length;
            refs = std::array<int, 3>{sel[0]->id, 0, 0};
        } else if (shapeOf(0) == SketchShape::Circle || shapeOf(0) == SketchShape::Arc) {
            if (!kind) {
                k = shapeOf(0) == SketchShape::Circle ? K::Diameter : K::Radius;
            }
            if (k == K::Radius || k == K::Diameter) {
                refs = std::array<int, 3>{sel[0]->id, 0, 0};
            }
        }
    } else if (sel.size() == 2) {
        const SketchShape a = shapeOf(0);
        const SketchShape b = shapeOf(1);
        if (a == SketchShape::Point && b == SketchShape::Point) {
            if (!kind || k == K::HorizontalDistance || k == K::VerticalDistance) {
                refs = std::array<int, 3>{sel[0]->id, sel[1]->id, 0};
            }
        } else if ((a == SketchShape::Point && b == SketchShape::Line) ||
                   (a == SketchShape::Line && b == SketchShape::Point)) {
            if (!kind) {
                k = K::Distance;
                refs = a == SketchShape::Point ? std::array<int, 3>{sel[0]->id, sel[1]->id, 0}
                                               : std::array<int, 3>{sel[1]->id, sel[0]->id, 0};
            }
        } else if (a == SketchShape::Line && b == SketchShape::Line && !kind) {
            const Vec2 u = sketch_.point(sel[0]->points[1]) - sketch_.point(sel[0]->points[0]);
            const Vec2 v = sketch_.point(sel[1]->points[1]) - sketch_.point(sel[1]->points[0]);
            const double sine = std::abs(cross(u, v)) / std::max(u.norm() * v.norm(), 1e-300);
            k = sine < 1e-6 ? K::Distance : K::Angle;
            refs = std::array<int, 3>{sel[0]->id, sel[1]->id, 0};
        }
    }
    if (!refs) {
        say(tr("Select a line, a circle or arc, two points, a point and a line, or two lines"));
        return;
    }
    double v = value.value_or(measure(k, *refs));
    if (!value) {
        bool ok = false;
        if (k == K::Angle) {
            v = QInputDialog::getDouble(this, tr("Angle"), tr("Angle (degrees):"),
                                        v * 180.0 / std::numbers::pi, 0.0, 360.0, 4, &ok) *
                std::numbers::pi / 180.0;
        } else {
            v = toMm(QInputDialog::getDouble(this, tr("Dimension"),
                                             tr("Value (%1):").arg(lengthSuffix(unit_).trimmed()),
                                             fromMm(v, unit_), 0.0, 1e6, lengthDecimals(unit_),
                                             &ok),
                     unit_);
        }
        if (!ok) {
            return;
        }
    }
    Sketch next = sketch_;
    addConstraint(next, k, *refs, v);
    message_.clear();
    commit(std::move(next));
}

void SketchEditor::editDimension(int constraintId) {
    const SketchConstraint* c = sketch_.findConstraint(constraintId);
    if (!c) {
        return;
    }
    bool ok = false;
    double v = c->value;
    if (c->kind == K::Angle) {
        v = QInputDialog::getDouble(this, tr("Angle"), tr("Angle (degrees):"),
                                    v * 180.0 / std::numbers::pi, 0.0, 360.0, 4, &ok) *
            std::numbers::pi / 180.0;
    } else {
        v = toMm(QInputDialog::getDouble(this, tr("Dimension"),
                                         tr("Value (%1):").arg(lengthSuffix(unit_).trimmed()),
                                         fromMm(v, unit_), 0.0, 1e6, lengthDecimals(unit_), &ok),
                 unit_);
    }
    if (!ok) {
        return;
    }
    Sketch next = sketch_;
    for (SketchConstraint& n : next.constraints) {
        if (n.id == constraintId) {
            n.value = v;
        }
    }
    commit(std::move(next));
}

} // namespace ocam::gui

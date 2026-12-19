// Command Engine planetary simulation (GPL v2 or later).
#include "commandsim/command_engine_orbit.h"
#include "commandsim/fmath.h"

#include <cmath>
#include <limits>

namespace commandsim {
namespace {
double Dot(DVec3 a, DVec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
DVec3 Cross(DVec3 a, DVec3 b) {
	return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
bool Finite(DVec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
DVec3 Offset(DVec3 a, DVec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
}

double CommandEngineSurfaceDistance(DVec3 a, DVec3 b, double radius) {
	// atan2 is well conditioned near both coincidence and antipodes.
	const auto normal = Cross(a, b);
	return radius * LibmAtan2(float(std::sqrt(Dot(normal, normal))), float(Dot(a,b)));
}

bool CommandEngineOrbit::Valid() const {
	if (!Finite(initial) || !Finite(focus) || !Finite(tangent) ||
	    !(eccentricity >= 0 && eccentricity < 1) || periodFrames < 0 || !std::isfinite(mass) || mass < 0) return false;
	if (!std::isfinite(exactPeriodFrames) || !std::isfinite(epochMeanAnomaly)) return false;
	if (exactPeriodFrames != 0 && (exactPeriodFrames < 2 || periodFrames < 2)) return false;
	if (periodFrames == 0) return eccentricity == 0 && epochMeanAnomaly == 0;
	const auto radial = Offset(initial, focus);
	const double r2 = Dot(radial, radial), t2 = Dot(tangent, tangent);
	return periodFrames >= 2 && r2 > 0 && t2 > 0 && std::isfinite(r2*t2) &&
	       std::abs(Dot(radial,tangent)) <= 1e-6 * std::sqrt(r2*t2);
}

DVec3 CommandEngineOrbit::Center(int frame) const {
	constexpr double tau = 6.2831853071795864769;
	if (exactPeriodFrames > 0 || epochMeanAnomaly != 0)
		return CenterAtMeanAnomaly(epochMeanAnomaly + tau * (frame / Period()));
	if (periodFrames == 0 || frame % periodFrames == 0) return initial;
	const int phase = frame % periodFrames;
	return CenterAtMeanAnomaly(tau * (double(phase) / periodFrames));
}

DVec3 CommandEngineOrbit::CenterAtMeanAnomaly(double mean) const {
	if (periodFrames == 0) return initial;
	constexpr double tau = 6.2831853071795864769;
	if (std::abs(mean) > tau) mean = std::remainder(mean, tau);
	double low = mean - eccentricity, high = mean + eccentricity;
	// E - e sin(E) = M is monotone throughout an elliptic orbit.
	for (int i = 0; i < 32 && high > low; ++i) {
		const double mid = (low + high) * 0.5;
		if (mid - eccentricity * Sin(float(mid)) < mean) low = mid;
		else high = mid;
	}
	float sine, cosine;
	SinCos(float((low+high)*0.5), sine, cosine);
	const auto radial = Offset(initial, focus);
	const double along = (cosine-eccentricity)/(1-eccentricity);
	const double across = sine * std::sqrt((1+eccentricity)/(1-eccentricity) *
	                                       Dot(radial,radial)/Dot(tangent,tangent));
	return {focus.x + along*radial.x + across*tangent.x,
	        focus.y + along*radial.y + across*tangent.y,
	        focus.z + along*radial.z + across*tangent.z};
}
namespace {
DVec3 Scaled(DVec3 v, double n) { return {v.x*n,v.y*n,v.z*n}; }
DVec3 Sum(DVec3 a, DVec3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
DVec3 Normalized(DVec3 v) { return Scaled(v,1/std::sqrt(Dot(v,v))); }
constexpr double pi = 3.14159265358979323846;
}

bool CommandEngineTransferArc::Begin(TransferStage next, DVec3 radial, DVec3 normal, double targetRadius,
                                     const CommandEngineOrbit& reference, int frame) {
	const double radius = std::sqrt(Dot(radial,radial));
	if (!(radius > 0 && targetRadius > 0 && Dot(normal,normal) > 0) || reference.periodFrames < 2) return false;
	const DVec3 refRadial = Offset(reference.initial,reference.focus);
	const double refAxis = std::sqrt(Dot(refRadial,refRadial))/(1-reference.eccentricity);
	const double axisRatio = (radius+targetRadius)/(2*refAxis);
	const bool startsAtApoapsis = radius > targetRadius;
	const auto peri = startsAtApoapsis ? Scaled(radial,-targetRadius/radius) : radial;
	shape = {peri,{},Normalized(Cross(normal,peri)),reference.periodFrames,
	         std::abs(radius-targetRadius)/(radius+targetRadius)};
	firstMean = startsAtApoapsis ? pi : 0;
	rate = 20*pi/(reference.Period()*axisRatio*std::sqrt(axisRatio));
	if (!shape.Valid() || !(rate > 0 && std::isfinite(rate))) return false;
	stage = next;
	start = frame;
	return true;
}

// The active transfer ellipse turns with the line joining the two gravity wells.
CommandEngineOrbit CommandEngineTransferArc::Facing(DVec3 periapsis) const {
	const auto normal = Normalized(Cross(shape.initial,shape.tangent));
	const auto projected = Offset(periapsis,Scaled(normal,Dot(normal,periapsis)));
	if (Dot(projected,projected) < 1e-12) return shape;
	auto result = shape;
	const auto direction = Normalized(projected);
	result.initial = Scaled(direction,std::sqrt(Dot(shape.initial,shape.initial)));
	result.tangent = Cross(normal,direction);
	return result;
}

void CommandEngineTransferArc::AlignAtEntry(DVec3 position, DVec3 periapsis) {
	const auto oriented = Facing(periapsis);
	const auto direction = Normalized(position);
	const double e = shape.eccentricity;
	const double transverse = Dot(direction,oriented.tangent);
	const double radial = Dot(direction,Normalized(oriented.initial));
	const double anomaly = LibmAtan2(float(std::sqrt(1-e*e)*transverse),float(e+radial));
	double mean = anomaly-e*Sin(float(anomaly));
	if (firstMean == pi && mean < 0) mean += 2*pi;
	firstMean = mean;
}

bool CommandEngineDeparture::Plan(const CommandEngineOrbit& initial, double parkingRadius, int order) {
	if (initial.parent < 0 || initial.periodFrames < 2 || order < 0 ||
	    order > std::numeric_limits<int>::max()-3 || !(parkingRadius > 0)) return false;
	// The stock order takes effect on the next 100 ms position sample.
	const DVec3 departure = Offset(initial.Center(order+3),initial.focus);
	const double apo = std::sqrt(Dot(departure,departure));
	if (!(apo > parkingRadius)) return false;
	const auto peri = Offset(initial.initial,initial.focus);
	const double axis = std::sqrt(Dot(peri,peri))/(1-initial.eccentricity);
	const double ratio = (apo+parkingRadius)/(2*axis);
	departureRate = 20*pi/(initial.Period()*ratio*std::sqrt(ratio));
	const double parkDelay = 3 + 3*std::ceil(pi/(3*departureRate));
	if (!(parkDelay <= std::numeric_limits<int>::max()-order)) return false;
	orderFrame = order;
	parkingFrame = order+int(parkDelay);
	normal = Normalized(Cross(peri,initial.tangent));
	const DVec3 inward = Scaled(Normalized(departure),-1);
	ellipse = {Sum(initial.focus,Scaled(inward,parkingRadius)),initial.focus,Cross(normal,inward),
	           initial.periodFrames,(apo-parkingRadius)/(apo+parkingRadius)};
	const auto entry = ellipse.CenterAtMeanAnomaly(pi + departureRate*(parkDelay-3));
	const auto radius = Offset(entry,initial.focus);
	const double circularRatio = std::sqrt(Dot(radius,radius))/axis;
	parkingRate = 20*pi/(initial.Period()*circularRatio*std::sqrt(circularRatio));
	circle = {entry,initial.focus,Cross(normal,Normalized(radius)),initial.periodFrames,0};
	return ellipse.Valid() && circle.Valid() && std::isfinite(parkingRate);
}

DVec3 CommandEngineDeparture::Position(const CommandEngineOrbit& initial, int frame) const {
	const int elapsed = frame-orderFrame;
	if (elapsed <= 3) return initial.Center(frame);
	if (frame < parkingFrame) return ellipse.CenterAtMeanAnomaly(pi + departureRate*(elapsed-3));
	return circle.CenterAtMeanAnomaly(parkingRate*(frame-parkingFrame));
}

bool CommandEngineDeparture::OutwardCrossing(DVec3 previous, DVec3 current, DVec3 outward) const {
	return Dot(current,outward) > 0 && Dot(Cross(outward,previous),normal) < 0 &&
	       Dot(Cross(outward,current),normal) >= 0;
}
}  // namespace commandsim

// Command Engine planetary simulation (GPL v2 or later).
#include "commandsim/command_engine_flight.h"
#include "commandsim/fmath.h"
#include <algorithm>
#include <cmath>

namespace commandsim {
namespace {
DVec3 add(DVec3 a,DVec3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
DVec3 mul(DVec3 a,double k) { return {a.x*k,a.y*k,a.z*k}; }
double dot(DVec3 a,DVec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
DVec3 mix(DVec3 a,DVec3 b,double t) { return add(mul(a,1-t),mul(b,t)); }
DVec3 normalized(DVec3 a) {
	const double n = std::sqrt(dot(a,a));
	return n > 0 ? mul(a,1/n) : DVec3{1,0,0};
}
}
DVec3 CommandEngineArc(DVec3 a,DVec3 b,double t) {
	if (t <= 0) return a;
	if (t >= 1) return b;
	const double cosine = std::clamp(dot(a,b),-1.0,1.0);
	DVec3 tangent = add(b,mul(a,-cosine));
	double sine = std::sqrt(dot(tangent,tangent));
	if (sine < 1e-10) {
		if (cosine > 0) return normalized(mix(a,b,t));
		DVec3 axis = std::abs(a.x) < 0.8 ? DVec3{1,0,0} : DVec3{0,1,0};
		tangent = add(axis,mul(a,-dot(axis,a)));
	}
	float s,c;
	SinCos(float(t)*LibmAtan2(float(sine),float(cosine)),s,c);
	return add(mul(a,c),mul(normalized(tangent),s));
}
namespace {
DVec3 climb(DVec3 start,DVec3 facing,double radius,double height,double t) {
	// Reach the orbital shell before traversing to the facing hemisphere.
	const double shell = std::max(400.0,height);
	if (t < 0.5) return mul(start,radius+height+(shell-height)*2*t);
	return mul(CommandEngineArc(start,facing,2*t-1),radius+shell);
}
}
int CommandEngineFlight::PlanetAt(int frame) const {
	if (frame < leave) return from;
	if (frame < enter) return -1;
	return to;
}
DVec3 CommandEngineFlight::Position(int frame,DVec3 source,double r1,DVec3 target,double r2) const {
	const DVec3 forward = normalized(add(target,mul(source,-1)));
	const DVec3 back = mul(forward,-1);
	if (frame < leave) {
		double t = std::clamp(double(frame-launch)/(leave-launch),0.0,1.0);
		return add(source,climb(origin,forward,r1,startHeight,t));
	}
	if (frame >= enter) {
		double t = std::clamp(double(land-frame)/(land-enter),0.0,1.0);
		return add(target,climb(destination,back,r2,endHeight,t));
	}
	const DVec3 a = add(source,mul(forward,r1+std::max(400.0,startHeight)));
	const DVec3 b = add(target,mul(back,r2+std::max(400.0,endHeight)));
	return mix(a,b,double(frame-leave)/(enter-leave));
}
} // namespace commandsim

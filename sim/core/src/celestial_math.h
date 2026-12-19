// Binary32 planar orbital math. Keep intermediate rounding independent of the host math library.
#pragma once
#include <cmath>

namespace barsim::celestial_math {

// Scalar evaluation of Eric Postpischil's published Intel Libm atan2f factors.
// https://github.com/apple-oss-distributions/Libm/blob/17a5f9daa3f5679f7536b26f133b40cc078753c3/Source/Intel/atan2f.s
inline float Atan2(float y, float x) {
	constexpr double pi = 3.14159265358979323846;
	const double ax = std::fabs(double(x)), ay = std::fabs(double(y));
	if (ay == 0) return std::copysign(std::signbit(x) ? 3.1415924f : 0.0f,y);
	if (ax == ay) return std::copysign(float(x < 0 ? 0.75*pi : 0.25*pi),y);
	const bool vertical = ay > ax;
	const double t = vertical ? -double(x)/y : double(y)/x;
	const double base = vertical ? std::copysign(pi/2,y) : (x < 0 ? std::copysign(pi,y) : 0.0);
	if (!vertical && x < 0 && std::fabs(t) < 0x1p-22) return std::copysign(3.1415924f,y);
	const double tt = t*t;
	const auto quartic = [tt](double a, double b) { return (tt+a)*tt+b; };
	const double lo = quartic(2.2971562298314634,2.444969229731641)*quartic(-2.9466967515109826,5.472844732445699);
	const double hi = quartic(0.020743200300742096,3.78888792878027)*quartic(-4.972107237621162,6.719707622359238);
	return float(base + (lo*t)*(hi*0.0029352921857004597));
}

inline void SinCos(float angle, float& sine, float& cosine) {
	constexpr double halfPi = 1.57079632679489661923;
	// The orbital solver supplies reduced angles, including a possibly unreduced apsis.
	double reduced = angle;
	if (std::fabs(reduced) > 8 * halfPi) reduced = std::remainder(reduced, 4 * halfPi);
	const int quadrant = int(std::round(reduced / halfPi));
	const double x = reduced - quadrant * halfPi;
	const double square = x*x;
	double sinTerm = x, cosTerm = 1, sinSum = x, cosSum = 1;
	for (int i = 1; i <= 9; ++i) {
		sinTerm *= -square / double((2*i)*(2*i+1));
		cosTerm *= -square / double((2*i-1)*(2*i));
		sinSum += sinTerm; cosSum += cosTerm;
	}
	switch (unsigned(quadrant) & 3u) {
	case 0: sine = float(sinSum); cosine = float(cosSum); break;
	case 1: sine = float(cosSum); cosine = float(-sinSum); break;
	case 2: sine = float(-sinSum); cosine = float(-cosSum); break;
	default: sine = float(-cosSum); cosine = float(sinSum); break;
	}
}

// Uniform minimax approximation to the radial cosine over one quadrant,
// fitted to sin/cos on [-pi/4,pi/4]. The caller supplies a bounded true anomaly.
inline float RadialComponent(float anomaly, bool wantCosine) {
	constexpr double sine[] = {0x1.921fb5443b5c3p+0, -0x1.4abbce56b2346p-1, 0x1.466bbacb00c84p-4,
	                           -0x1.32ca9e6b5d76dp-8, 0x1.4bc89923a776dp-13};
	constexpr double cosine[] = {0x1.ffffffff97c48p-1, -0x1.3bd3cc7323545p+0, 0x1.03c1dc1bb015fp-2,
	                             -0x1.55c57b06f476ep-6, 0x1.d9c364efc4630p-11};
	const double phase = double(anomaly) * 0.63661977236758134308;
	const int quadrant = int(std::nearbyint(phase));
	const double t = phase - quadrant;
	const bool odd = (quadrant & 1) != 0;
	const bool useSine = wantCosine ? odd : !odd;
	const double* coefficients = useSine ? sine : cosine;
	double v = coefficients[4];
	for (int i = 3; i >= 0; --i) v = coefficients[i] + (t*t)*v;
	if (useSine) v *= t;
	return float(((quadrant + int(wantCosine)) & 2) ? -v : v);
}

// Coefficients from Eric Postpischil's published Apple Libm Intel acosf (July 2007).
// https://github.com/apple-oss-distributions/Libm/blob/17a5f9daa3f5679f7536b26f133b40cc078753c3/Source/Intel/acosf.s
inline float Acos(float value) {
	if (value == -1.0f) return 3.1415924f;
	constexpr double pi = 3.14159265358979323846;
	const double x = value, mag = std::abs(x);
	if (mag <= 0.62000000476837158) {
		const double sq = x*x;
		const double p = ((sq + 1.5714407739207254)*sq + 1.2521077245762257)*(-0.07009458946846487*x);
		const double q = ((sq - 1.5375796594506042)*sq + 1.8992998261460659)*sq;
		return float(p*q - (x - pi/2));
	}
	const double p = (mag + 2.718503856013275)*mag + 14.730370144722242;
	const double q = (mag - 8.607342814175255)*mag + 27.092748466396048;
	const double scale = 0.001475254770791044*(4.999999720603234 - 3.333333463718496 + 1.0);
	const double positive = std::sqrt(1.0 - mag)*p*q*scale;
	return float(x < 0 ? pi - positive : positive);
}
}

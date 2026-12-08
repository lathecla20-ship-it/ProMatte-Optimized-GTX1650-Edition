#include "temporal/temporal_stabilizer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace promatte {

void TemporalStabilizer::reset()
{
	hasHistory_ = false;
	w_ = h_ = 0;
	prevCoverage_ = 0.f;
	dropoutHoldFrames_ = 0;
}

void TemporalStabilizer::computeMotion(const uint8_t *luma, uint32_t w, uint32_t h)
{
	const size_t n = size_t(w) * h;
	motion_.resize(n);
	tmp_.resize(n);
	// |diff| normalised to [0,1]
	const float inv255 = 1.f / 255.f;
	for (size_t i = 0; i < n; ++i)
		tmp_[i] = float(std::abs(int(luma[i]) - int(prevLuma_[i]))) * inv255;

	// Separable 5x5 box blur (radius 2) with O(1) sliding window and branchless interior.
	constexpr int r = 2;
	constexpr float inv5 = 0.2f;

	// Horizontal pass: tmp_ -> motion_
	if (w >= 5) {
		for (uint32_t y = 0; y < h; ++y) {
			const float *row = tmp_.data() + size_t(y) * w;
			float *out = motion_.data() + size_t(y) * w;
			// Left border (x = 0, 1)
			out[0] = (row[0] + row[1] + row[2]) * (1.f / 3.f);
			out[1] = (row[0] + row[1] + row[2] + row[3]) * 0.25f;
			// Interior sliding window (x = 2 .. w - 3)
			float sum = row[0] + row[1] + row[2] + row[3] + row[4];
			out[2] = sum * inv5;
			for (uint32_t x = 3; x + 2 < w; ++x) {
				sum += row[x + 2] - row[x - 3];
				out[x] = sum * inv5;
			}
			// Right border (x = w - 2, w - 1)
			out[w - 2] = (row[w - 4] + row[w - 3] + row[w - 2] + row[w - 1]) * 0.25f;
			out[w - 1] = (row[w - 3] + row[w - 2] + row[w - 1]) * (1.f / 3.f);
		}
	} else {
		for (uint32_t y = 0; y < h; ++y) {
			const float *row = tmp_.data() + size_t(y) * w;
			float *out = motion_.data() + size_t(y) * w;
			for (uint32_t x = 0; x < w; ++x) {
				float acc = 0.f;
				int cnt = 0;
				for (int dx = -r; dx <= r; ++dx) {
					int xx = int(x) + dx;
					if (xx >= 0 && xx < int(w)) {
						acc += row[xx];
						++cnt;
					}
				}
				out[x] = acc / float(cnt);
			}
		}
	}

	// Vertical pass: motion_ -> tmp_ (row-major for L1 cache locality)
	if (h >= 5) {
		const float *r0 = motion_.data();
		const float *r1 = r0 + w;
		const float *r2 = r0 + size_t(w) * 2;
		const float *r3 = r0 + size_t(w) * 3;
		float *o0 = tmp_.data();
		float *o1 = o0 + w;
		for (uint32_t x = 0; x < w; ++x) {
			o0[x] = (r0[x] + r1[x] + r2[x]) * (1.f / 3.f);
			o1[x] = (r0[x] + r1[x] + r2[x] + r3[x]) * 0.25f;
		}
		for (uint32_t y = 2; y + 2 < h; ++y) {
			const float *rm2 = motion_.data() + size_t(y - 2) * w;
			const float *rm1 = motion_.data() + size_t(y - 1) * w;
			const float *rc = motion_.data() + size_t(y) * w;
			const float *rp1 = motion_.data() + size_t(y + 1) * w;
			const float *rp2 = motion_.data() + size_t(y + 2) * w;
			float *out = tmp_.data() + size_t(y) * w;
			for (uint32_t x = 0; x < w; ++x)
				out[x] = (rm2[x] + rm1[x] + rc[x] + rp1[x] + rp2[x]) * inv5;
		}
		const float *rl4 = motion_.data() + size_t(h - 4) * w;
		const float *rl3 = motion_.data() + size_t(h - 3) * w;
		const float *rl2 = motion_.data() + size_t(h - 2) * w;
		const float *rl1 = motion_.data() + size_t(h - 1) * w;
		float *ol2 = tmp_.data() + size_t(h - 2) * w;
		float *ol1 = tmp_.data() + size_t(h - 1) * w;
		for (uint32_t x = 0; x < w; ++x) {
			ol2[x] = (rl4[x] + rl3[x] + rl2[x] + rl1[x]) * 0.25f;
			ol1[x] = (rl3[x] + rl2[x] + rl1[x]) * (1.f / 3.f);
		}
	} else {
		for (uint32_t y = 0; y < h; ++y) {
			float *out = tmp_.data() + size_t(y) * w;
			for (uint32_t x = 0; x < w; ++x) {
				float acc = 0.f;
				int cnt = 0;
				for (int dy = -r; dy <= r; ++dy) {
					int yy = int(y) + dy;
					if (yy >= 0 && yy < int(h)) {
						acc += motion_[size_t(yy) * w + x];
						++cnt;
					}
				}
				out[x] = acc / float(cnt);
			}
		}
	}
	motion_.swap(tmp_);
}

void TemporalStabilizer::process(float *alpha, const uint8_t *luma, uint32_t w, uint32_t h, double dtMs,
				 bool recurrentModel)
{
	const size_t n = size_t(w) * h;
	if (n == 0)
		return;
	if (w != w_ || h != h_ || !hasHistory_ || prevAlpha_.size() != n) {
		prevAlpha_.assign(alpha, alpha + n);
		prevLuma_.assign(luma, luma + n);
		motion_.assign(n, 0.f);
		double sum = 0.0;
		for (size_t i = 0; i < n; ++i)
			sum += alpha[i];
		prevCoverage_ = float(sum / double(n));
		dropoutHoldFrames_ = 0;
		w_ = w;
		h_ = h;
		hasHistory_ = true;
		return;
	}
	if (!params_.enabled) {
		std::copy_n(alpha, n, prevAlpha_.data());
		std::copy_n(luma, n, prevLuma_.data());
		dropoutHoldFrames_ = 0;
		return;
	}

	// Detection dropout guard: if a valid subject suddenly disappears in 1 frame
	// (e.g. exposure flicker or motion blur glitch), hold the last valid matte
	// gently for up to maxDropoutHoldFrames instead of flashing to empty.
	if (params_.dropoutGuard && prevCoverage_ > 0.04f) {
		double curSum = 0.0;
		// Subsample every 4th pixel for O(n/4) fast coverage check.
		size_t samples = 0;
		for (size_t i = 0; i < n; i += 4) {
			curSum += alpha[i];
			++samples;
		}
		const float curCoverage = samples ? float(curSum / double(samples)) : 0.f;
		if (curCoverage < prevCoverage_ * 0.25f && dropoutHoldFrames_ < params_.maxDropoutHoldFrames) {
			++dropoutHoldFrames_;
			constexpr float kHold = 0.08f;
			for (size_t i = 0; i < n; ++i) {
				float out = prevAlpha_[i] + kHold * (alpha[i] - prevAlpha_[i]);
				alpha[i] = out;
				prevAlpha_[i] = out;
			}
			std::copy_n(luma, n, prevLuma_.data());
			return;
		}
		if (curCoverage >= prevCoverage_ * 0.25f)
			dropoutHoldFrames_ = 0;
	}

	computeMotion(luma, w, h);

	float stability = std::clamp(params_.stability, 0.f, 1.f);
	if (recurrentModel)
		stability *= std::clamp(params_.recurrentScale, 0.f, 1.f);
	// k_static: blend factor in fully static areas. stability 0 -> 1.0 (off), 1 -> 0.04.
	const float kStatic = std::clamp(1.f - stability * 0.96f, 0.04f, 1.f);
	// Motion threshold: higher motionResponse => smaller luma change needed to unlock.
	const float motionResponse = std::clamp(params_.motionResponse, 0.f, 1.f);
	const float motionLo = 0.006f;
	const float motionHi = motionLo + (0.18f - 0.15f * motionResponse); // 0.18 .. 0.03
	const float invRange = 1.f / std::max(motionHi - motionLo, 1e-4f);

	// Frame-time compensation: precompute 256-entry LUT once per frame instead of
	// calling std::pow() ~200,000 times per frame when AI FPS < 30.
	const double frames = std::clamp(dtMs / 33.333, 1.0, 8.0);
	const bool compensate = frames > 1.001;
	float kLut[256];
	if (compensate) {
		for (int i = 0; i < 256; ++i) {
			double kv = double(i) / 255.0;
			kLut[i] = float(1.0 - std::pow(1.0 - kv, frames));
		}
	}

	double outSum = 0.0;
	for (size_t i = 0; i < n; ++i) {
		float m = std::clamp((motion_[i] - motionLo) * invRange, 0.f, 1.f);
		m = m * m * (3.f - 2.f * m); // smoothstep
		float k = kStatic + (1.f - kStatic) * m;
		// Large disagreement = genuine change (e.g. arm entering the frame): let it through.
		float prev = prevAlpha_[i];
		float cur = alpha[i];
		float diff = std::abs(cur - prev);
		if (diff > 0.6f)
			k = std::max(k, 0.75f);
		else if (diff > 0.35f)
			k = std::max(k, 0.4f);
		if (compensate)
			k = kLut[std::clamp(int(k * 255.f + 0.5f), 0, 255)];
		float out = prev + k * (cur - prev);
		alpha[i] = out;
		prevAlpha_[i] = out;
		outSum += out;
	}
	prevCoverage_ = float(outSum / double(n));
	std::copy_n(luma, n, prevLuma_.data());
}

} // namespace promatte

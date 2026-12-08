#include "postprocessing/matte_refine.h"

#include <algorithm>
#include <cmath>

namespace promatte {

void MatteRefiner::process(float *alpha, uint32_t w, uint32_t h, const RefineParams &p)
{
	const size_t n = size_t(w) * h;
	if (n == 0)
		return;
	if (p.minComponentArea > 0.f || p.maxHoleArea > 0.f)
		filterComponents(alpha, w, h, p.minComponentArea, p.maxHoleArea);
	if (p.shiftPixels != 0)
		morphShift(alpha, w, h, p.shiftPixels);
	applyConfidenceCurve(alpha, n, p.threshold, p.softness);
}

void MatteRefiner::applyConfidenceCurve(float *alpha, size_t n, float threshold, float softness)
{
	threshold = std::clamp(threshold, 0.01f, 0.99f);
	softness = std::clamp(softness, 0.0f, 0.5f);
	if (softness < 1e-4f) {
		for (size_t i = 0; i < n; ++i)
			alpha[i] = alpha[i] >= threshold ? 1.f : 0.f;
		return;
	}
	const float lo = threshold - softness;
	const float inv = 1.f / (2.f * softness);
	for (size_t i = 0; i < n; ++i) {
		float t = std::clamp((alpha[i] - lo) * inv, 0.f, 1.f);
		alpha[i] = t * t * (3.f - 2.f * t);
	}
}

void MatteRefiner::morphShift(float *alpha, uint32_t w, uint32_t h, int shiftPixels)
{
	const size_t n = size_t(w) * h;
	if (w == 0 || h == 0)
		return;
	tmp_.resize(n);
	const bool dilate = shiftPixels > 0;
	int iterations = std::min(std::abs(shiftPixels), 8);
	for (int it = 0; it < iterations; ++it) {
		// Separable 3x3 min/max: horizontal into tmp_, vertical back into alpha.
		if (dilate) {
			for (uint32_t y = 0; y < h; ++y) {
				const float *row = alpha + size_t(y) * w;
				float *out = tmp_.data() + size_t(y) * w;
				out[0] = w > 1 ? std::max(row[0], row[1]) : row[0];
				for (uint32_t x = 1; x + 1 < w; ++x)
					out[x] = std::max({row[x - 1], row[x], row[x + 1]});
				if (w > 1)
					out[w - 1] = std::max(row[w - 2], row[w - 1]);
			}
			for (uint32_t y = 0; y < h; ++y) {
				float *out = alpha + size_t(y) * w;
				const float *cur = tmp_.data() + size_t(y) * w;
				const float *up = tmp_.data() + size_t(y > 0 ? y - 1 : 0) * w;
				const float *dn = tmp_.data() + size_t(y + 1 < h ? y + 1 : h - 1) * w;
				for (uint32_t x = 0; x < w; ++x)
					out[x] = std::max({up[x], cur[x], dn[x]});
			}
		} else {
			for (uint32_t y = 0; y < h; ++y) {
				const float *row = alpha + size_t(y) * w;
				float *out = tmp_.data() + size_t(y) * w;
				out[0] = w > 1 ? std::min(row[0], row[1]) : row[0];
				for (uint32_t x = 1; x + 1 < w; ++x)
					out[x] = std::min({row[x - 1], row[x], row[x + 1]});
				if (w > 1)
					out[w - 1] = std::min(row[w - 2], row[w - 1]);
			}
			for (uint32_t y = 0; y < h; ++y) {
				float *out = alpha + size_t(y) * w;
				const float *cur = tmp_.data() + size_t(y) * w;
				const float *up = tmp_.data() + size_t(y > 0 ? y - 1 : 0) * w;
				const float *dn = tmp_.data() + size_t(y + 1 < h ? y + 1 : h - 1) * w;
				for (uint32_t x = 0; x < w; ++x)
					out[x] = std::min({up[x], cur[x], dn[x]});
			}
		}
	}
}

int MatteRefiner::filterComponents(float *alpha, uint32_t w, uint32_t h, float minComponentArea, float maxHoleArea)
{
	const size_t n = size_t(w) * h;
	if (n == 0)
		return 0;
	labels_.assign(n, 0);
	stack_.clear();
	if (stack_.capacity() < n / 4 + 16)
		stack_.reserve(n / 4 + 16);

	// Reuse member vectors (zero per-frame heap allocations after warm-up).
	compAreas_.clear();
	compTouchesBorder_.clear();
	compSign_.clear();
	compAreas_.push_back(0); // index 0 unused
	compTouchesBorder_.push_back(0);
	compSign_.push_back(0);

	auto isFg = [&](size_t i) { return alpha[i] > 0.5f; };
	const uint32_t w1 = w - 1;
	const uint32_t h1 = h - 1;

	int nextId = 1;
	for (uint32_t sy = 0; sy < h; ++sy) {
		const size_t rowBase = size_t(sy) * w;
		for (uint32_t sx = 0; sx < w; ++sx) {
			const size_t start = rowBase + sx;
			if (labels_[start] != 0)
				continue;
			const bool fg = isFg(start);
			const int id = nextId++;
			const int32_t signedId = fg ? id : -id;
			uint32_t area = 0;
			uint8_t border = 0;
			// Pack (y << 16) | x to avoid integer div/mod inside the inner loop.
			stack_.push_back((sy << 16) | sx);
			labels_[start] = signedId;
			while (!stack_.empty()) {
				const uint32_t packed = stack_.back();
				stack_.pop_back();
				const uint32_t x = packed & 0xFFFFu;
				const uint32_t y = packed >> 16;
				const size_t i = size_t(y) * w + x;
				++area;
				if (x == 0 || y == 0 || x == w1 || y == h1)
					border = 1;
				if (x > 0 && labels_[i - 1] == 0 && isFg(i - 1) == fg) {
					labels_[i - 1] = signedId;
					stack_.push_back((y << 16) | (x - 1));
				}
				if (x < w1 && labels_[i + 1] == 0 && isFg(i + 1) == fg) {
					labels_[i + 1] = signedId;
					stack_.push_back((y << 16) | (x + 1));
				}
				if (y > 0 && labels_[i - w] == 0 && isFg(i - w) == fg) {
					labels_[i - w] = signedId;
					stack_.push_back(((y - 1) << 16) | x);
				}
				if (y < h1 && labels_[i + w] == 0 && isFg(i + w) == fg) {
					labels_[i + w] = signedId;
					stack_.push_back(((y + 1) << 16) | x);
				}
			}
			compAreas_.push_back(area);
			compTouchesBorder_.push_back(border);
			compSign_.push_back(fg ? 1 : -1);
		}
	}

	// Decide which components to flip.
	const float total = float(n);
	compFlip_.assign(compAreas_.size(), 0);
	int removed = 0;
	int largestFg = 0;
	uint32_t largestArea = 0;
	for (int id = 1; id < nextId; ++id) {
		if (compSign_[size_t(id)] > 0 && compAreas_[size_t(id)] > largestArea) {
			largestArea = compAreas_[size_t(id)];
			largestFg = id;
		}
	}
	bool anyFlip = false;
	for (int id = 1; id < nextId; ++id) {
		const float frac = float(compAreas_[size_t(id)]) / total;
		if (compSign_[size_t(id)] > 0) {
			if (minComponentArea > 0.f && id != largestFg && frac < minComponentArea) {
				compFlip_[size_t(id)] = 1;
				++removed;
				anyFlip = true;
			}
		} else {
			if (maxHoleArea > 0.f && !compTouchesBorder_[size_t(id)] && frac < maxHoleArea) {
				compFlip_[size_t(id)] = 1;
				anyFlip = true;
			}
		}
	}
	if (anyFlip) {
		for (size_t i = 0; i < n; ++i) {
			const int l = labels_[i];
			if (compFlip_[size_t(l > 0 ? l : -l)])
				alpha[i] = l > 0 ? 0.f : 1.f;
		}
	}
	return removed;
}

} // namespace promatte

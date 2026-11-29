// src/core/treemap.cpp — v0.2.0 pure disk-usage helpers (navigator/disk_usage.hpp): squarified
// treemap layout (Bruls, Huizing & van Wijk 2000), recursive size sort, and largest-N flattening.
// The scanner itself lives in src/ops (disk_scanner.cpp).
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <numeric>
#include <vector>

#include <navigator/disk_usage.hpp>

namespace navigator::disk_usage {
namespace {

// Worst aspect ratio of a row with total area `sum`, largest area `max_a`, smallest `min_a`,
// laid along a side of length `side`.
[[nodiscard]] double worst_ratio(double sum, double max_a, double min_a, double side) noexcept {
    if (sum <= 0.0 || min_a <= 0.0 || side <= 0.0) {
        return std::numeric_limits<double>::infinity();
    }
    const double side2 = side * side;
    const double sum2 = sum * sum;
    return std::max(side2 * max_a / sum2, sum2 / (side2 * min_a));
}

[[nodiscard]] bool larger_first(const DiskNode& a, const DiskNode& b, bool use_disk) {
    const std::uint64_t ab = a.effective_bytes(use_disk);
    const std::uint64_t bb = b.effective_bytes(use_disk);
    if (ab != bb) {
        return ab > bb;
    }
    if (a.name != b.name) {
        return a.name < b.name;
    }
    return a.path.native() < b.path.native();
}

} // namespace

std::vector<TreemapRect> squarify(Span<const std::uint64_t> weights, TreemapBounds bounds) {
    std::vector<TreemapRect> out;
    if (!(bounds.width > 0.0F) || !(bounds.height > 0.0F)) {
        return out;
    }
    std::vector<std::size_t> order;
    order.reserve(weights.size());
    long double total = 0.0L;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        if (weights[i] > 0) {
            order.push_back(i);
            total += static_cast<long double>(weights[i]);
        }
    }
    if (order.empty()) {
        return out;
    }
    // Descending weight; ties keep the input order (deterministic).
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return weights[a] > weights[b]; });

    double x = bounds.x;
    double y = bounds.y;
    double w = bounds.width;
    double h = bounds.height;
    const double scale = (w * h) / static_cast<double>(total);

    std::vector<double> area(order.size());
    for (std::size_t k = 0; k < order.size(); ++k) {
        area[k] = static_cast<double>(weights[order[k]]) * scale;
    }

    out.reserve(order.size());
    std::size_t i = 0;
    while (i < order.size()) {
        const double side = std::min(w, h);
        double sum = area[i];
        double worst = worst_ratio(sum, area[i], area[i], side);
        std::size_t j = i + 1;
        while (j < order.size()) {
            const double next_sum = sum + area[j];
            const double next_worst = worst_ratio(next_sum, area[i], area[j], side);
            if (next_worst > worst) {
                break;
            }
            sum = next_sum;
            worst = next_worst;
            ++j;
        }
        const bool last_row = (j == order.size());
        if (w >= h) {
            // Column along the left edge.
            double col_w = (h > 0.0) ? sum / h : 0.0;
            if (last_row || col_w > w) {
                col_w = w;
            }
            double yy = y;
            for (std::size_t k = i; k < j; ++k) {
                double rh = (sum > 0.0) ? area[k] / sum * h : 0.0;
                if (k + 1 == j) {
                    rh = std::max(0.0, (y + h) - yy);
                }
                const std::size_t idx = order[k];
                out.push_back(
                    TreemapRect{idx, static_cast<float>(x), static_cast<float>(yy),
                                static_cast<float>(col_w), static_cast<float>(rh), weights[idx],
                                static_cast<double>(weights[idx]) / static_cast<double>(total)});
                yy += rh;
            }
            x += col_w;
            w = std::max(0.0, w - col_w);
        } else {
            // Row along the top edge.
            double row_h = (w > 0.0) ? sum / w : 0.0;
            if (last_row || row_h > h) {
                row_h = h;
            }
            double xx = x;
            for (std::size_t k = i; k < j; ++k) {
                double rw = (sum > 0.0) ? area[k] / sum * w : 0.0;
                if (k + 1 == j) {
                    rw = std::max(0.0, (x + w) - xx);
                }
                const std::size_t idx = order[k];
                out.push_back(
                    TreemapRect{idx, static_cast<float>(xx), static_cast<float>(y),
                                static_cast<float>(rw), static_cast<float>(row_h), weights[idx],
                                static_cast<double>(weights[idx]) / static_cast<double>(total)});
                xx += rw;
            }
            y += row_h;
            h = std::max(0.0, h - row_h);
        }
        i = j;
    }
    return out;
}

std::vector<TreemapRect> squarify_children(const DiskNode& node, TreemapBounds bounds,
                                           bool use_disk_bytes) {
    std::vector<std::uint64_t> weights;
    weights.reserve(node.children.size());
    for (const DiskNode& c : node.children) {
        weights.push_back(c.effective_bytes(use_disk_bytes));
    }
    return squarify(weights, bounds);
}

void sort_tree_by_size(DiskNode& root, bool use_disk_bytes) {
    // Explicit stack: scanned trees can be deeper than the call stack is comfortable with.
    std::vector<DiskNode*> stack{&root};
    while (!stack.empty()) {
        DiskNode* node = stack.back();
        stack.pop_back();
        std::sort(node->children.begin(), node->children.end(),
                  [use_disk_bytes](const DiskNode& a, const DiskNode& b) {
                      return larger_first(a, b, use_disk_bytes);
                  });
        for (DiskNode& c : node->children) {
            if (!c.children.empty()) {
                stack.push_back(&c);
            }
        }
    }
}

std::vector<FlatEntry> flatten_largest(const DiskNode& root, std::size_t limit,
                                       bool include_directories, bool use_disk_bytes) {
    std::vector<FlatEntry> out;
    if (limit == 0) {
        return out;
    }
    // Min-heap (by larger_first order) of the best `limit` nodes seen so far.
    const auto heap_cmp = [use_disk_bytes](const DiskNode* a, const DiskNode* b) {
        return larger_first(*a, *b, use_disk_bytes);
    };
    std::vector<const DiskNode*> heap;
    std::vector<const DiskNode*> stack;
    stack.reserve(root.children.size());
    for (const DiskNode& c : root.children) {
        stack.push_back(&c);
    }
    while (!stack.empty()) {
        const DiskNode* node = stack.back();
        stack.pop_back();
        for (const DiskNode& c : node->children) {
            stack.push_back(&c);
        }
        if (node->is_directory && !include_directories) {
            continue;
        }
        if (heap.size() < limit) {
            heap.push_back(node);
            std::push_heap(heap.begin(), heap.end(), heap_cmp);
        } else if (larger_first(*node, *heap.front(), use_disk_bytes)) {
            std::pop_heap(heap.begin(), heap.end(), heap_cmp);
            heap.back() = node;
            std::push_heap(heap.begin(), heap.end(), heap_cmp);
        }
    }
    std::sort(heap.begin(), heap.end(), heap_cmp);
    const std::uint64_t total = root.effective_bytes(use_disk_bytes);
    out.reserve(heap.size());
    for (const DiskNode* n : heap) {
        const std::uint64_t bytes = n->effective_bytes(use_disk_bytes);
        const double fraction =
            total > 0 ? std::min(1.0, static_cast<double>(bytes) / static_cast<double>(total))
                      : 0.0;
        out.push_back(FlatEntry{n->path, n->name, bytes, n->is_directory, fraction});
    }
    return out;
}

} // namespace navigator::disk_usage

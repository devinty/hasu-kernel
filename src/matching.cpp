#include "engine.hpp"
#include <map>
#include <algorithm>

namespace hasu {
// Dinic residual graph. Only group nodes can carry multiple units.
// With at most 128 groups, level paths have at most 257 edges.
std::vector<std::vector<int64_t>> match_groups(const Json &counts,
        const std::vector<std::vector<int64_t>> &pools, const Progress &progress) {
    struct Edge { size_t to, reverse; int capacity; };
    const size_t source = pools.size(), sink = source + 1;
    std::vector<std::vector<Edge>> graph(sink + 1);
    auto connect = [&](size_t a, size_t b, int capacity) {
        graph[a].push_back({b, graph[b].size(), capacity});
        graph[b].push_back({a, graph[a].size()-1, 0});
    };
    size_t work = 0;
    auto poll = [&] { if (++work % 4096 == 0) progress.report(0,0); };
    progress.report(0,0);
    std::map<int64_t,size_t> nodes;
    for (size_t g=0; g<pools.size(); ++g) {
        connect(source,g,counts.at(g).get<int>());
        for (auto id : pools[g]) {
            poll();
            auto [node, fresh] = nodes.emplace(id,graph.size());
            if (fresh) {
                graph.emplace_back();
                connect(node->second,sink,1);
            }
            connect(g,node->second,1);
        }
    }
    std::vector<int> level(graph.size());
    std::vector<size_t> next(graph.size()), queue;
    auto augment = [&](auto &&visit, size_t node) -> bool {
        if (node == sink) return true;
        for (auto &i = next[node]; i < graph[node].size(); ++i) {
            poll();
            auto &edge = graph[node][i];
            if (edge.capacity && level[edge.to] == level[node]+1 && visit(visit,edge.to)) {
                --edge.capacity;
                ++graph[edge.to][edge.reverse].capacity;
                return true;
            }
        }
        return false;
    };
    for (;;) {
        std::fill(level.begin(),level.end(),-1);
        level[source] = 0;
        queue.assign(1,source);
        for (size_t i=0; i<queue.size(); ++i) {
            auto node = queue[i];
            for (const auto &edge : graph[node]) {
                poll();
                if (edge.capacity && level[edge.to] < 0) {
                    level[edge.to] = level[node]+1;
                    queue.push_back(edge.to);
                }
            }
        }
        if (level[sink] < 0) break;
        std::fill(next.begin(),next.end(),0);
        while (augment(augment,source)) {}
    }
    std::vector<std::vector<int64_t>> result(pools.size());
    for (size_t g=0; g<pools.size(); ++g)
        for (size_t i=0; i<pools[g].size(); ++i) {
            poll();
            // First edge is the reverse edge to the source.
            if (!graph[g][i+1].capacity) result[g].push_back(pools[g][i]);
        }
    return result;
}
}

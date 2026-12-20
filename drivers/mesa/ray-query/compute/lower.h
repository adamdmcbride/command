// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <vector>
#include <cstddef>
std::vector<uint32_t> lowerQuery(const uint32_t *words, size_t count, uint64_t proofAddress, bool *traversal = nullptr, bool mixed = false, uint64_t history = 0);
enum class QueryTile { Lanes, Vertical, Groups, Nested };
std::vector<uint32_t> coherentQueries(const uint32_t *words,size_t count,QueryTile layout);
std::vector<uint32_t> stabilizeGroups(const uint32_t *words,size_t count);

#ifdef COMMAND_QUERY_RELAY
std::vector<uint32_t> gatherQuery(const uint32_t*,size_t,uint64_t);
#endif

#ifdef COMMAND_DESCRIPTOR_PAGES
std::vector<uint32_t> pageDescriptors(const uint32_t*,size_t);
#endif

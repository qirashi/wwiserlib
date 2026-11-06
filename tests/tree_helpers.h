#pragma once

#include "bank_builder.h"

#include <wwiser/wwiser.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string_view>

// Lookups in a parsed bank tree for tests.

inline std::unique_ptr<wwiser::Root> parse(const BankBuilder& bank) {
    return wwiser::parse_bank(bank.data(), "test.bnk");
}

inline const wwiser::Object& child_object(const wwiser::Node& node, std::size_t index) {
    REQUIRE(index < node.children().size());
    REQUIRE(node.children()[index]->kind() == wwiser::NodeKind::Object);
    return static_cast<const wwiser::Object&>(*node.children()[index]);
}

inline const wwiser::Node& child_of(const wwiser::Node& node, wwiser::NodeKind kind, std::string_view name) {
    const auto& children = node.children();
    const auto it = std::ranges::find_if(
        children, [&](const auto& child) { return child->kind() == kind && child->name() == name; });
    REQUIRE(it != children.end());
    return **it;
}

inline const wwiser::Field& field_of(const wwiser::Node& node, std::string_view name) {
    return static_cast<const wwiser::Field&>(child_of(node, wwiser::NodeKind::Field, name));
}

inline const wwiser::Object& object_of(const wwiser::Node& node, std::string_view name) {
    return static_cast<const wwiser::Object&>(child_of(node, wwiser::NodeKind::Object, name));
}

inline bool has_error(const wwiser::Node& node) {
    return std::ranges::any_of(node.children(),
                               [](const auto& child) { return child->kind() == wwiser::NodeKind::Error; });
}

// Items of the HIRC chunk of a bank with BKHD + HIRC.
inline const wwiser::Node& hirc_item_list(const wwiser::Root& root) {
    return child_of(child_object(root, 1), wwiser::NodeKind::List, "listLoadedItem");
}

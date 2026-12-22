// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#pragma once

#include "utils/assert.h"
#include "utils/string_pool.hpp"
#include <format>
#include <optional>
#include <string>

namespace kepler {

    enum class UnaryOperatorKind {
        MathematicalNegation,
        LogicalNegation,
    };

    enum class BinaryOperatorKind {
        // Mathematical Operators
        Plus,
        Minus,
        Multiplication,
        Division,
        Modulo,
        LessThan,
        GreaterThan,
        Equals,
        // Not equals isn't really a separate operator
        // User defined types use equals and then negate the result for not equals (so that only one method has to be overridden)
        // However, builtin types still use a separate llvm instruction, which is why not equals is still needed as a separate operator kind
        NotEquals,
        LessEquals,
        GreaterEquals,

        // Logical Operators
        LogicalAnd,
        LogicalOr,
    };

    enum class CompoundAssignmentKind {
        PlusEquals,
        MinusEquals,
        MultiplicationEquals,
        DivisionEquals,
        ModuloEquals,
    };

    StringId get_operator_identifier_id(UnaryOperatorKind operator_kind);
    StringId get_operator_identifier_id(BinaryOperatorKind operator_kind);
    std::optional<UnaryOperatorKind> get_unary_operator_kind_from_identifier_id(StringId method_identifier_id);
    std::optional<BinaryOperatorKind> get_binary_operator_kind_from_identifier_id(StringId method_identifier_id);
    bool is_overridable_operator(UnaryOperatorKind operator_kind);
    bool is_overridable_operator(BinaryOperatorKind operator_kind);
    bool is_boolean_operator(UnaryOperatorKind operator_kind);
    bool is_boolean_operator(BinaryOperatorKind operator_kind);
    BinaryOperatorKind get_underlying_operator_kind(BinaryOperatorKind operator_kind);
    BinaryOperatorKind get_binary_operator_kind_from_compound_assignment(CompoundAssignmentKind assignment_kind);

}

template <>
struct std::formatter<kepler::UnaryOperatorKind> : std::formatter<std::string> {
    auto format(const kepler::UnaryOperatorKind& operator_kind, std::format_context& ctx) const {
        switch (operator_kind) {
            // Mathematical Operators
            case kepler::UnaryOperatorKind::MathematicalNegation:
                return std::formatter<std::string>::format("-", ctx);
            case kepler::UnaryOperatorKind::LogicalNegation:
                return std::formatter<std::string>::format("!", ctx);
        }
        KPL_ASSERT_UNREACHABLE("Missing format implementation for unary operator kind '{}'", static_cast<int>(operator_kind));
    }
};

template <>
struct std::formatter<kepler::BinaryOperatorKind> : std::formatter<std::string> {
    auto format(const kepler::BinaryOperatorKind& operator_kind, std::format_context& ctx) const {
        switch (operator_kind) {
            // Mathematical Operators
            case kepler::BinaryOperatorKind::Plus:
                return std::formatter<std::string>::format("+", ctx);
            case kepler::BinaryOperatorKind::Minus:
                return std::formatter<std::string>::format("-", ctx);
            case kepler::BinaryOperatorKind::Multiplication:
                return std::formatter<std::string>::format("*", ctx);
            case kepler::BinaryOperatorKind::Division:
                return std::formatter<std::string>::format("/", ctx);
            case kepler::BinaryOperatorKind::Modulo:
                return std::formatter<std::string>::format("%", ctx);
            case kepler::BinaryOperatorKind::LessThan:
                return std::formatter<std::string>::format("<", ctx);
            case kepler::BinaryOperatorKind::GreaterThan:
                return std::formatter<std::string>::format(">", ctx);
            case kepler::BinaryOperatorKind::Equals:
                return std::formatter<std::string>::format("==", ctx);
            case kepler::BinaryOperatorKind::NotEquals:
                return std::formatter<std::string>::format("!=", ctx);
            case kepler::BinaryOperatorKind::LessEquals:
                return std::formatter<std::string>::format("<=", ctx);
            case kepler::BinaryOperatorKind::GreaterEquals:
                return std::formatter<std::string>::format(">=", ctx);

            // Logical Operators
            case kepler::BinaryOperatorKind::LogicalAnd:
                return std::formatter<std::string>::format("&&", ctx);
            case kepler::BinaryOperatorKind::LogicalOr:
                return std::formatter<std::string>::format("||", ctx);
        }
        KPL_ASSERT_UNREACHABLE("Missing format implementation for binary operator kind '{}'", static_cast<int>(operator_kind));
    }
};

template <>
struct std::formatter<kepler::CompoundAssignmentKind> : std::formatter<std::string> {
    auto format(const kepler::CompoundAssignmentKind& assignment_kind, std::format_context& ctx) const {
        switch (assignment_kind) {
            // Mathematical Operators
            case kepler::CompoundAssignmentKind::PlusEquals:
                return std::formatter<std::string>::format("+=", ctx);
            case kepler::CompoundAssignmentKind::MinusEquals:
                return std::formatter<std::string>::format("-=", ctx);
            case kepler::CompoundAssignmentKind::MultiplicationEquals:
                return std::formatter<std::string>::format("*=", ctx);
            case kepler::CompoundAssignmentKind::DivisionEquals:
                return std::formatter<std::string>::format("/=", ctx);
            case kepler::CompoundAssignmentKind::ModuloEquals:
                return std::formatter<std::string>::format("%=", ctx);
        }
        KPL_ASSERT_UNREACHABLE("Missing format implementation for compound assignment kind '{}'", static_cast<int>(assignment_kind));
    }
};

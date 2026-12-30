// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#pragma once

#include "ast/abstract_syntax_tree.hpp"
#include "ast/ast_node.hpp"
#include "ast/ast_pass.hpp"
#include "ast/enum.hpp"
#include "ast/expressions/binary_expression.hpp"
#include "ast/expressions/call_expression.hpp"
#include "ast/expressions/member_expression.hpp"
#include "ast/expressions/object_initializer_expression.hpp"
#include "ast/expressions/unary_expression.hpp"
#include "ast/expressions/variable_expression.hpp"
#include "ast/extern.hpp"
#include "ast/function.hpp"
#include "ast/prototype.hpp"
#include "ast/statements/assignment_statement.hpp"
#include "ast/statements/for_statement.hpp"
#include "ast/statements/if_statement.hpp"
#include "ast/statements/return_statement.hpp"
#include "ast/statements/variable_definition_statement.hpp"
#include "ast/struct.hpp"
#include "diagnostics/diagnostic.hpp"
#include "diagnostics/diagnostic_sink.hpp"
#include "diagnostics/source_location.hpp"
#include "lexer/operator_kind.hpp"
#include "semantic_analysis/module.hpp"
#include "semantic_analysis/symbol.hpp"
#include "semantic_analysis/symbol_id.hpp"
#include "semantic_analysis/symbol_table.hpp"
#include "type_system/type.hpp"
#include "type_system/type_table.hpp"
#include "utils/assert.h"
#include "utils/identifier_path.hpp"
#include "utils/string_pool.hpp"
#include <cstdint>
#include <expected>
#include <optional>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace kepler {

    struct NameResolutionResult {
        bool poisoned = false;
    };

    struct OperatorSignatureData {
        TypeId return_type_id;
        StringId identifier_id;
        uint32_t parameter_count;
    };

    class NameResolutionPass : public ASTPass<void> {
    public:
        NameResolutionPass(DiagnosticSink& diagnostic_sink, SymbolTable& symbol_table, TypeTable& type_table);
        void run(std::vector<AbstractSyntaxTree>& asts) override;

    private:
        DiagnosticSink& diagnostic_sink;
        SymbolTable& symbol_table;
        TypeTable& type_table;
        ModuleId module_id;
        // We can't use builtin_utils for this because we map identifier ids to symbols here instead of type kinds
        std::unordered_map<StringId, SymbolId> builtin_type_symbol_ids;

        void register_builtin_type_symbol(TypeKind type_kind);
        void create_types_and_type_symbols(const std::vector<TypeNode*>& type_nodes);
        void create_prototype_symbols(const std::vector<ASTNode*>& top_level_nodes);
        NameResolutionResult create_prototype_symbol(Prototype* prototype, LinkageKind linkage_kind, const SourceLocation& linkage_source_location) const;
        NameResolutionResult ensure_special_method_semantics(Prototype* prototype,
            TypeId object_type_id,
            StringId method_identifier_id,
            uint32_t parameter_count) const;
        void ensure_operator_signature(Prototype* prototype,
            const OperatorSignatureData& expected_signature,
            const OperatorSignatureData& actual_signature) const;

        void create_type_members(const std::vector<TypeNode*>& type_nodes);
        void create_struct_members(Struct* struct_node);
        void create_enum_members(Enum* enum_node);
        NameResolutionResult resolve_nodes(std::vector<ASTNode*>& nodes) const;
        NameResolutionResult resolve_node(ASTNode* node) const;
        void resolve_extern(Extern* ext) const;
        void resolve_function(Function* function) const;
        NameResolutionResult resolve_prototype(Prototype* prototype) const;
        NameResolutionResult resolve_assignment_statement(AssignmentStatement* statement, SymbolId variable_symbol_id) const;
        NameResolutionResult resolve_for_statement(ForStatement* statement) const;
        NameResolutionResult resolve_if_statement(IfStatement* statement) const;
        NameResolutionResult resolve_return_statement(ReturnStatement* statement) const;
        NameResolutionResult resolve_variable_definition_statement(VariableDefinitionStatement* statement) const;
        NameResolutionResult resolve_binary_expression(BinaryExpression* expression) const;
        NameResolutionResult resolve_call_expression(CallExpression* expression) const;
        NameResolutionResult resolve_member_expression(MemberExpression* expression) const;
        NameResolutionResult resolve_object_initializer_expression(ObjectInitializerExpression* expression) const;
        NameResolutionResult resolve_unary_expression(UnaryExpression* expression) const;
        NameResolutionResult resolve_variable_expression(VariableExpression* expression, SymbolId variable_symbol_id) const;

        std::expected<TypeSymbol*, Diagnostic> resolve_type_identifier_to_type_symbol(StringId type_identifier_id,
            const std::optional<IdentifierPath>& module_path = std::nullopt) const;

        template <typename T>
        // clang-format off
        NameResolutionResult ensure_operator_semantics(Prototype* prototype,
            TypeId object_type_id,
            StringId method_identifier_id,
            uint32_t parameter_count,
            T operator_kind) const
        {
            // clang-format on
            KPL_ASSERT_NOT_NULLPTR(prototype);
            KPL_ASSERT_THAT(prototype->return_type_id != TypeId::invalid());
            KPL_ASSERT_THAT(prototype->node_kind != ASTNodeKind::Poison);
            KPL_ASSERT_THAT(object_type_id != TypeId::invalid());
            KPL_ASSERT_THAT(method_identifier_id != StringId::invalid());
            using ValueType = std::decay_t<decltype(operator_kind)>;
            constexpr bool is_unary_operator = std::is_same_v<ValueType, UnaryOperatorKind>;
            constexpr bool is_binary_operator = std::is_same_v<ValueType, BinaryOperatorKind>;
            if constexpr (!is_unary_operator && !is_binary_operator) {
                KPL_ASSERT_UNREACHABLE("ensure_operator_signature template can only be used with UnaryOperatorKind or BinaryOperatorKind");
            }

            // Ensure that operator is overridable
            if (!is_overridable_operator(operator_kind)) {
                const std::string message = std::format("Operator '{}' is not overridable", operator_kind);
                diagnostic_sink.report(DiagnosticCode::OperatorIsNotOverridable, std::move(message), prototype->identifier_source_location);
                return {.poisoned = false};
            }

            // Ensure operator signature
            T underlying_operator_kind = operator_kind;
            if constexpr (is_binary_operator) {
                underlying_operator_kind = get_underlying_operator_kind(operator_kind);
            }
            OperatorSignatureData expected_signature{
                .return_type_id = object_type_id,
                .identifier_id = get_operator_identifier_id(underlying_operator_kind),
                .parameter_count = is_unary_operator ? 1 : 2,
            };
            if (is_boolean_operator(underlying_operator_kind)) {
                expected_signature.return_type_id = get_builtin_type_id(TypeKind::Bool);
            }

            const OperatorSignatureData actual_signature{
                .return_type_id = prototype->return_type_id,
                .identifier_id = method_identifier_id,
                .parameter_count = parameter_count,
            };
            ensure_operator_signature(prototype, expected_signature, actual_signature);
            return {.poisoned = prototype->node_kind == ASTNodeKind::Poison};
        }
    };

}

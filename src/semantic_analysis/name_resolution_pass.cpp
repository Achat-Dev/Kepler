// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#include "semantic_analysis/name_resolution_pass.hpp"
#include "ast/abstract_syntax_tree.hpp"
#include "ast/ast_node.hpp"
#include "ast/enum.hpp"
#include "ast/expressions/binary_expression.hpp"
#include "ast/expressions/call_expression.hpp"
#include "ast/expressions/expression.hpp"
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
#include "ast/statements/module_statement.hpp"
#include "ast/statements/return_statement.hpp"
#include "ast/statements/variable_definition_statement.hpp"
#include "ast/struct.hpp"
#include "diagnostics/diagnostic.hpp"
#include "diagnostics/source_location.hpp"
#include "lexer/operator_kind.hpp"
#include "semantic_analysis/module.hpp"
#include "semantic_analysis/scope.hpp"
#include "semantic_analysis/symbol.hpp"
#include "semantic_analysis/symbol_id.hpp"
#include "semantic_analysis/symbol_table.hpp"
#include "type_system/type.hpp"
#include "utils/assert.hpp"
#include "utils/constants.hpp"
#include "utils/identifier_path.hpp"
#include "utils/string_pool.hpp"
#include "utils/string_utils.hpp"
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace kepler {

    NameResolutionPass::NameResolutionPass(DiagnosticSink& diagnostic_sink, SymbolTable& symbol_table, TypeTable& type_table)
        : diagnostic_sink(diagnostic_sink), symbol_table(symbol_table), type_table(type_table) {
        if (builtin_type_symbol_ids.empty()) {
            register_builtin_type_symbol(TypeKind::Void);
            register_builtin_type_symbol(TypeKind::Bool);
            register_builtin_type_symbol(TypeKind::String);
            register_builtin_type_symbol(TypeKind::I8);
            register_builtin_type_symbol(TypeKind::I16);
            register_builtin_type_symbol(TypeKind::I32);
            register_builtin_type_symbol(TypeKind::I64);
            register_builtin_type_symbol(TypeKind::U8);
            register_builtin_type_symbol(TypeKind::U16);
            register_builtin_type_symbol(TypeKind::U32);
            register_builtin_type_symbol(TypeKind::U64);
            register_builtin_type_symbol(TypeKind::F32);
            register_builtin_type_symbol(TypeKind::F64);
        }
    }

    void NameResolutionPass::register_builtin_type_symbol(TypeKind type_kind) {
        KPL_ASSERT_THAT(is_builtin_type_kind(type_kind));
        const Symbol* type_symbol = symbol_table.lookup(get_builtin_type_symbol_id(type_kind));
        builtin_type_symbol_ids.emplace(type_symbol->identifier_id, type_symbol->id);
    }

    void NameResolutionPass::run(std::vector<AbstractSyntaxTree>& asts) {
        KPL_ASSERT_THAT(!asts.empty());
        // Create user defined types
        for (AbstractSyntaxTree& ast : asts) {
            KPL_ASSERT_NOT_NULLPTR(ast.module_statement);
            KPL_ASSERT_THAT(ast.module_statement->module_id != ModuleId::invalid());
            module_id = ast.module_statement->module_id;
            create_types_and_type_symbols(ast.type_nodes);
        }

        // Create prototype symbols and type members (requires all types to exist)
        // The enum members could theorectially be created in the previous loop, which could save a bit of performance,
        // but I think it's cleaner this way
        for (AbstractSyntaxTree& ast : asts) {
            KPL_ASSERT_NOT_NULLPTR(ast.module_statement);
            KPL_ASSERT_THAT(ast.module_statement->module_id != ModuleId::invalid());
            module_id = ast.module_statement->module_id;
            create_prototype_symbols(ast.top_level_nodes);
            create_type_members(ast.type_nodes);
        }

        // Resolve all remaining names (requires all types and prototypes to exists)
        for (AbstractSyntaxTree& ast : asts) {
            KPL_ASSERT_NOT_NULLPTR(ast.module_statement);
            KPL_ASSERT_THAT(ast.module_statement->module_id != ModuleId::invalid());
            module_id = ast.module_statement->module_id;
            resolve_nodes(ast.top_level_nodes);
        }

        // Cleanup state
        module_id = ModuleId::invalid();
    }

    void NameResolutionPass::create_types_and_type_symbols(const std::vector<TypeNode*>& type_nodes) {
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());
        for (TypeNode* type_node : type_nodes) {
            // Create symbol
            KPL_ASSERT_THAT(type_node->identifier_id != StringId::invalid());
            KPL_ASSERT_THAT(type_node->type_id == TypeId::invalid());
            const auto symbol_id = symbol_table.create_type(module_id, type_node->identifier_id, type_node->linkage_kind, false);
            if (!symbol_id.has_value()) {
                const Diagnostic& diagnostic = symbol_id.error();
                diagnostic_sink.report(diagnostic.code, diagnostic.message, type_node->source_location);
                type_node->node_kind = ASTNodeKind::Poison;
                continue;
            }

            // Create type
            TypeId type_id;
            switch (type_node->node_kind) {
                case ASTNodeKind::Struct: {
                    type_id = type_table.create_struct(type_node->identifier_id, symbol_id.value());
                    break;
                }
                case ASTNodeKind::Enum: {
                    Enum* enum_node = static_cast<Enum*>(type_node);
                    TypeId underlying_type_id;
                    // Determining the underlying type id here is ok because it can only be a builtin integer type, which already exists
                    if (enum_node->underlying_type_identifier_id == StringId::invalid()) {
                        underlying_type_id = get_builtin_type_id(TypeKind::I32);
                    } else {
                        const auto underlying_type_symbol = resolve_type_identifier_to_type_symbol(enum_node->underlying_type_identifier_id);
                        if (!underlying_type_symbol.has_value()) {
                            const Diagnostic& diagnostic = underlying_type_symbol.error();
                            diagnostic_sink.report(diagnostic.code, std::move(diagnostic.message), enum_node->underlying_type_source_location);
                            enum_node->node_kind = ASTNodeKind::Poison;
                            continue;
                        }
                        KPL_ASSERT_NOT_NULLPTR(underlying_type_symbol.value());
                        KPL_ASSERT_THAT(underlying_type_symbol.value()->type_id != TypeId::invalid());
                        underlying_type_id = underlying_type_symbol.value()->type_id;
                    }
                    enum_node->underlying_type_id = underlying_type_id;
                    type_id = type_table.create_enum(enum_node->identifier_id, symbol_id.value(), underlying_type_id);
                    break;
                }
                default:
                    KPL_ASSERT_UNREACHABLE("Cannot create types and type symbols for node kind '{}'", static_cast<int>(type_node->node_kind));
            }
            KPL_ASSERT_THAT(type_id != TypeId::invalid());
            Symbol* symbol = symbol_table.lookup(symbol_id.value());
            symbol->type_id = type_id;
            type_node->type_id = type_id;

            // Create builtin methods for type if there are any
            if (type_node->node_kind == ASTNodeKind::Enum) {
                create_builtin_enum_methods(type_id, symbol_table, type_table);
            }
        }
    }

    void NameResolutionPass::create_prototype_symbols(const std::vector<ASTNode*>& top_level_nodes) {
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());
        for (ASTNode* node : top_level_nodes) {
            KPL_ASSERT_NOT_NULLPTR(node);
            switch (node->node_kind) {
                case ASTNodeKind::Extern: {
                    Extern* ext = static_cast<Extern*>(node);
                    KPL_ASSERT_NOT_NULLPTR(ext->prototype);
                    const NameResolutionResult resolution_result = create_prototype_symbol(ext->prototype,
                        ext->linkage_kind,
                        ext->linkage_source_location);
                    if (resolution_result.poisoned) {
                        ext->node_kind = ASTNodeKind::Poison;
                    }
                    break;
                }
                case ASTNodeKind::Function: {
                    Function* function = static_cast<Function*>(node);
                    KPL_ASSERT_NOT_NULLPTR(function->prototype);
                    const NameResolutionResult resolution_result = create_prototype_symbol(function->prototype,
                        function->linkage_kind,
                        function->linkage_source_location);
                    if (resolution_result.poisoned) {
                        function->node_kind = ASTNodeKind::Poison;
                    }
                    break;
                }
                default:
                    KPL_ASSERT_UNREACHABLE("Invalid ast node kind '{}' on top level during name resolution", node->node_kind);
            }
        }
    }

    // clang-format off
    NameResolutionResult NameResolutionPass::create_prototype_symbol(Prototype* prototype,
        LinkageKind linkage_kind,
        const SourceLocation& linkage_source_location) const
    {
        // clang-format on
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());
        KPL_ASSERT_NOT_NULLPTR(prototype);
        KPL_ASSERT_THAT(prototype->symbol_id == SymbolId::invalid());
        KPL_ASSERT_THAT(prototype->return_type_id == TypeId::invalid());
        KPL_ASSERT_THAT(prototype->node_kind != ASTNodeKind::Poison);

        // Check if valid return type
        const auto return_type_symbol = resolve_type_identifier_to_type_symbol(prototype->return_type_identifier.identifier_id,
            prototype->return_type_identifier.module_path);
        if (!return_type_symbol.has_value()) {
            const Diagnostic& diagnostic = return_type_symbol.error();
            diagnostic_sink.report(diagnostic.code, std::move(diagnostic.message), get_full_type_source_location(prototype->return_type_identifier));
            prototype->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        } else {
            KPL_ASSERT_NOT_NULLPTR(return_type_symbol.value());
            KPL_ASSERT_THAT(return_type_symbol.value()->type_id != TypeId::invalid());
            prototype->return_type_id = return_type_symbol.value()->type_id;
        }

        // Check if valid identifier
        TypeSymbol* object_type_symbol = nullptr;
        StringId method_identifier_id;
        const StringId identifier_id = std::visit(
            [this, prototype, &object_type_symbol, &method_identifier_id](const auto& prototype_identifier) -> StringId {
                using ValueType = std::decay_t<decltype(prototype_identifier)>;
                if constexpr (std::is_same_v<ValueType, StringId>) {
                    KPL_ASSERT_THAT(prototype_identifier != StringId::invalid());
                    const auto identifier_type_symbol = resolve_type_identifier_to_type_symbol(prototype_identifier);
                    if (identifier_type_symbol.has_value()) {
                        const std::string message = std::format("Type name '{}' cannot be used as an identifier",
                            StringPool::get().lookup(prototype_identifier));
                        diagnostic_sink.report(DiagnosticCode::TypeCannotBeUsedAsIdentifier, std::move(message), prototype->source_location);
                        return StringId::invalid();
                    }
                    return prototype_identifier;
                } else if constexpr (std::is_same_v<ValueType, MemberFunctionIdentifier>) {
                    KPL_ASSERT_THAT(prototype_identifier.type_identifier_id != StringId::invalid());
                    KPL_ASSERT_THAT(prototype_identifier.identifier_id != StringId::invalid());
                    // Resolve type part of path (*Type*.Function)
                    const auto type_symbol = resolve_type_identifier_to_type_symbol(prototype_identifier.type_identifier_id);
                    if (!type_symbol.has_value()) {
                        const Diagnostic& diagnostic = type_symbol.error();
                        diagnostic_sink.report(diagnostic.code, std::move(diagnostic.message), prototype_identifier.type_source_location);
                        return StringId::invalid();
                    }
                    object_type_symbol = type_symbol.value();
                    // Resolve member identifier part of path (Type.*Function*)
                    const auto identifier_type_id = resolve_type_identifier_to_type_symbol(prototype_identifier.identifier_id);
                    if (identifier_type_id.has_value()) {
                        const std::string message = std::format("Type name '{}' cannot be used as a member function identifier",
                            StringPool::get().lookup(prototype_identifier.identifier_id));
                        diagnostic_sink.report(DiagnosticCode::TypeCannotBeUsedAsIdentifier, std::move(message), prototype_identifier.identifier_source_location);
                        return StringId::invalid();
                    }
                    method_identifier_id = prototype_identifier.identifier_id;
                    return get_prototype_identifier_id(prototype);
                }
                KPL_ASSERT_UNREACHABLE("Missing visit implementation for PrototypeIdentifier '{}'",
                    typeid(prototype_identifier).name());
            },
            prototype->identifier);
        if (identifier_id == StringId::invalid()) {
            prototype->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }

        // Check if valid parameters
        std::vector<TypeId> parameter_type_ids;
        std::vector<StringId> parameter_type_identifier_ids;
        parameter_type_ids.reserve(prototype->parameter_data.size());
        parameter_type_identifier_ids.reserve(prototype->parameter_data.size());
        for (ParameterData& parameter_data : prototype->parameter_data) {
            KPL_ASSERT_THAT(parameter_data.type_id == TypeId::invalid());
            KPL_ASSERT_THAT(parameter_data.type_identifier.identifier_id != StringId::invalid());
            const auto parameter_type_symbol = resolve_type_identifier_to_type_symbol(parameter_data.type_identifier.identifier_id,
                parameter_data.type_identifier.module_path);
            if (!parameter_type_symbol.has_value()) {
                const Diagnostic& diagnostic = parameter_type_symbol.error();
                diagnostic_sink.report(diagnostic.code, std::move(diagnostic.message), get_full_type_source_location(parameter_data.type_identifier));
                prototype->node_kind = ASTNodeKind::Poison;
                return {.poisoned = true};
            }
            KPL_ASSERT_NOT_NULLPTR(parameter_type_symbol.value());
            const TypeId parameter_type_id = parameter_type_symbol.value()->type_id;
            KPL_ASSERT_THAT(parameter_type_id != TypeId::invalid());
            parameter_data.type_id = parameter_type_id;
            parameter_type_ids.push_back(parameter_type_id);
            parameter_type_identifier_ids.push_back(parameter_data.type_identifier.identifier_id);
        }

        // Ensure that variadic is only used in extern functions
        if (prototype->is_variadic && !is_extern_linkage_kind(linkage_kind)) {
            diagnostic_sink.report(DiagnosticCode::InvalidVariadic,
                "Only functions that are declared as 'extern' can be variadic",
                prototype->variadic_source_location);
            prototype->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }

        // Ensure that the method signature is correct if it's a special method
        if (object_type_symbol != nullptr && method_identifier_id != StringId::invalid()) {
            const NameResolutionResult special_method_signature_nrr = ensure_special_method_semantics(prototype,
                object_type_symbol->type_id,
                method_identifier_id,
                parameter_type_ids.size());
            if (special_method_signature_nrr.poisoned) {
                prototype->node_kind = ASTNodeKind::Poison;
                return {.poisoned = true};
            }
        }

        const auto symbol_id = symbol_table.create_prototype(module_id,
            return_type_symbol.value()->type_id,
            identifier_id,
            linkage_kind,
            std::move(parameter_type_ids),
            std::move(parameter_type_identifier_ids),
            prototype->is_variadic,
            object_type_symbol == nullptr ? SymbolId::invalid() : object_type_symbol->id,
            false);
        if (!symbol_id.has_value()) {
            const Diagnostic& diagnostic = symbol_id.error();
            if (diagnostic.code == DiagnosticCode::MismatchingLinkageKind) {
                diagnostic_sink.report(diagnostic.code, diagnostic.message, linkage_source_location);
            } else {
                diagnostic_sink.report(diagnostic.code, diagnostic.message, prototype->source_location);
            }
            prototype->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        prototype->symbol_id = symbol_id.value();
        return {.poisoned = false};
    }

    // clang-format off
    NameResolutionResult NameResolutionPass::ensure_special_method_semantics(Prototype* prototype,
        TypeId object_type_id,
        StringId method_identifier_id,
        uint32_t parameter_count) const
    {
        // clang-format on
        // Make sure that the signature of the prototype is correct if it's a special method (operator or cast)
        // We do this here even though it has something to do with typechecking because that way
        // we don't even create the prototype symbol, which means that it will never show as the result of a search,
        // which will result in better performance
        KPL_ASSERT_NOT_NULLPTR(prototype);
        KPL_ASSERT_THAT(prototype->return_type_id != TypeId::invalid());
        KPL_ASSERT_THAT(prototype->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(object_type_id != TypeId::invalid());
        KPL_ASSERT_THAT(method_identifier_id != StringId::invalid());
        // Ensure cast signature
        if (method_identifier_id == constants::cast_identifier_id && prototype->return_type_id != object_type_id) {
            const std::string message = std::format("Type mismatch: A cast must return the type it's defined for (expected '{}', got '{}')",
                *type_table.lookup(object_type_id),
                *type_table.lookup(prototype->return_type_id));
            diagnostic_sink.report(DiagnosticCode::MismatchingCastReturnType,
                std::move(message),
                prototype->return_type_identifier.source_location);
            prototype->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }

        // Ensure binary operator signature
        const auto binary_operator_kind = get_binary_operator_kind_from_identifier_id(method_identifier_id);
        if (binary_operator_kind.has_value()) {
            return ensure_operator_semantics(prototype, object_type_id, method_identifier_id, parameter_count, binary_operator_kind.value());
        }
        // Ensure unary operator signature
        const auto unary_operator_kind = get_unary_operator_kind_from_identifier_id(method_identifier_id);
        if (unary_operator_kind.has_value()) {
            return ensure_operator_semantics(prototype, object_type_id, method_identifier_id, parameter_count, unary_operator_kind.value());
        }
        return {.poisoned = prototype->node_kind == ASTNodeKind::Poison};
    }

    // clang-format off
    void NameResolutionPass::ensure_operator_signature(Prototype* prototype,
        const OperatorSignatureData& expected_signature,
        const OperatorSignatureData& actual_signature) const
    {
        // clang-format on
        KPL_ASSERT_NOT_NULLPTR(prototype);
        KPL_ASSERT_THAT(expected_signature.identifier_id != StringId::invalid());
        KPL_ASSERT_THAT(expected_signature.return_type_id != TypeId::invalid());
        KPL_ASSERT_THAT(actual_signature.identifier_id != StringId::invalid());
        KPL_ASSERT_THAT(actual_signature.return_type_id != TypeId::invalid());
        if (prototype->node_kind == ASTNodeKind::Poison) {
            return;
        }
        if (expected_signature.identifier_id != actual_signature.identifier_id) {
            return;
        }

        if (expected_signature.return_type_id != actual_signature.return_type_id) {
            std::string message = "Type mismatch: Operator '" + StringPool::get().lookup(expected_signature.identifier_id) + "' must return ";
            if (expected_signature.return_type_id == get_builtin_type_id(TypeKind::Bool)) {
                message += std::format("'{}', got '{}'",
                    *type_table.lookup(expected_signature.return_type_id),
                    *type_table.lookup(actual_signature.return_type_id));
            } else {
                message += std::format("the type it's defined for (expected '{}', got '{}')",
                    *type_table.lookup(expected_signature.return_type_id),
                    *type_table.lookup(actual_signature.return_type_id));
            }
            diagnostic_sink.report(DiagnosticCode::TypeMismatch, std::move(message), prototype->return_type_identifier.source_location);
            prototype->node_kind = ASTNodeKind::Poison;
            return;
        }

        if (expected_signature.parameter_count != actual_signature.parameter_count) {
            const std::string message = std::format("Parameter count mismatch: Operator '{}' expects {} parameters, got {}",
                StringPool::get().lookup(expected_signature.identifier_id),
                expected_signature.parameter_count,
                actual_signature.parameter_count);
            SourceLocation source_location{.file_id = prototype->source_location.file_id};
            if (expected_signature.parameter_count > actual_signature.parameter_count) {
                // Less parameters than expected, highlight the closing bracket
                // (This highlights the position after the identifier of the last parameter, which is usually the closing bracket.
                // The user could theoretically put an extra space or newline there, which would highlight the wrong position,
                // but that will hopefully not happen too often)
                const SourceLocation& last_parameter_location = prototype->parameter_data.back().identifier_source_location;
                source_location.position = last_parameter_location.position + 1;
                source_location.size = 1;
            } else {
                // More parameters than expected, highlight them
                source_location.position = get_full_type_source_location(prototype->parameter_data[expected_signature.parameter_count].type_identifier).position;
                const SourceLocation& last_parameter_location = prototype->parameter_data.back().identifier_source_location;
                const size_t last_parameter_end_position = last_parameter_location.position + last_parameter_location.size;
                source_location.size = last_parameter_end_position - source_location.position;
            }
            diagnostic_sink.report(DiagnosticCode::MismatchingOperatorParameterCount, std::move(message), std::move(source_location));
            prototype->node_kind = ASTNodeKind::Poison;
            return;
        }
    }

    void NameResolutionPass::create_type_members(const std::vector<TypeNode*>& type_nodes) {
        for (TypeNode* type_node : type_nodes) {
            KPL_ASSERT_NOT_NULLPTR(type_node);
            KPL_ASSERT_THAT(type_node->identifier_id != StringId::invalid());
            KPL_ASSERT_THAT(type_node->type_id != TypeId::invalid());
            switch (type_node->node_kind) {
                case ASTNodeKind::Struct:
                    create_struct_members(static_cast<Struct*>(type_node));
                    break;
                case ASTNodeKind::Enum:
                    create_enum_members(static_cast<Enum*>(type_node));
                    break;
                default:
                    KPL_ASSERT_UNREACHABLE("Cannot create type members for node kind '{}'", type_node->node_kind);
            }
        }
    }

    void NameResolutionPass::create_struct_members(Struct* struct_node) {
        std::vector<StructNodeMember> valid_members;
        for (StructNodeMember& member : struct_node->members) {
            KPL_ASSERT_THAT(member.type_identifier.identifier_id != StringId::invalid());
            KPL_ASSERT_THAT(member.type_id == TypeId::invalid());
            // Check if valid type
            const auto type_symbol = resolve_type_identifier_to_type_symbol(member.type_identifier.identifier_id, member.type_identifier.module_path);
            if (!type_symbol.has_value()) {
                const Diagnostic& diagnostic = type_symbol.error();
                diagnostic_sink.report(diagnostic.code, std::move(diagnostic.message), get_full_type_source_location(member.type_identifier));
                struct_node->node_kind = ASTNodeKind::Poison;
                continue;
            }
            KPL_ASSERT_NOT_NULLPTR(type_symbol.value());
            KPL_ASSERT_THAT(type_symbol.value()->type_id != TypeId::invalid());
            member.type_id = type_symbol.value()->type_id;
            // Check if valid identifier
            const auto identifier_type_symbol = resolve_type_identifier_to_type_symbol(member.identifier_id);
            if (identifier_type_symbol.has_value()) {
                const std::string message = std::format("Type name '{}' cannot be used as an identifier",
                    StringPool::get().lookup(member.identifier_id));
                diagnostic_sink.report(DiagnosticCode::TypeCannotBeUsedAsIdentifier, std::move(message), member.identifier_source_location);
                struct_node->node_kind = ASTNodeKind::Poison;
                continue;
            }
            // Check if duplicate identifier
            bool is_duplicate_member = false;
            for (const StructNodeMember& valid_member : valid_members) {
                if (member.identifier_id == valid_member.identifier_id) {
                    const std::string message = std::format("Member with identifier '{}' already exists in struct '{}'",
                        StringPool::get().lookup(member.identifier_id),
                        StringPool::get().lookup(struct_node->identifier_id));
                    diagnostic_sink.report(DiagnosticCode::MemberAlreadyExists, std::move(message), member.identifier_source_location);
                    struct_node->node_kind = ASTNodeKind::Poison;
                    is_duplicate_member = true;
                    break;
                }
            }
            if (is_duplicate_member) {
                continue;
            }

            valid_members.push_back(member);
        }
        type_table.create_struct_members(struct_node->type_id, valid_members);
    }

    void NameResolutionPass::create_enum_members(Enum* enum_node) {
        std::vector<EnumNodeMember> valid_members;
        for (EnumNodeMember& member : enum_node->members) {
            KPL_ASSERT_THAT(member.identifier_id != StringId::invalid());
            // Check if duplicate identifier
            bool is_duplicate_member = false;
            for (const EnumNodeMember& valid_member : valid_members) {
                if (member.identifier_id == valid_member.identifier_id) {
                    const std::string message = std::format("Value with identifier '{}' already exists in enum '{}'",
                        StringPool::get().lookup(member.identifier_id),
                        StringPool::get().lookup(enum_node->identifier_id));
                    diagnostic_sink.report(DiagnosticCode::MemberAlreadyExists, std::move(message), member.identifier_source_location);
                    enum_node->node_kind = ASTNodeKind::Poison;
                    is_duplicate_member = true;
                    break;
                }
            }
            if (is_duplicate_member) {
                continue;
            }

            valid_members.push_back(member);
        }
        type_table.create_enum_members(enum_node->type_id, valid_members);
    }

    NameResolutionResult NameResolutionPass::resolve_nodes(std::vector<ASTNode*>& nodes) const {
        bool poisoned = false;
        for (ASTNode* node : nodes) {
            KPL_ASSERT_NOT_NULLPTR(node);
            const NameResolutionResult resolution_result = resolve_node(node);
            if (resolution_result.poisoned) {
                poisoned = true;
            }
        }
        return {.poisoned = poisoned};
    }

    NameResolutionResult NameResolutionPass::resolve_node(ASTNode* node) const {
        KPL_ASSERT_NOT_NULLPTR(node);
        switch (node->node_kind) {
            case ASTNodeKind::Struct:
            case ASTNodeKind::Enum:
            case ASTNodeKind::Prototype:
            case ASTNodeKind::ImportStatement:
            case ASTNodeKind::ModuleStatement:
                KPL_ASSERT_UNREACHABLE("Cannot do name resolution for node kind '{}' as part of the top level nodes", node->node_kind);

            // Literals cannot be analysed for symbols
            case ASTNodeKind::BooleanLiteralExpression:
            case ASTNodeKind::FloatingPointLiteralExpression:
            case ASTNodeKind::IntegerLiteralExpression:
            case ASTNodeKind::StringLiteralExpression:
                return {.poisoned = false};

            case ASTNodeKind::Poison:
                return {.poisoned = true};
            case ASTNodeKind::Extern:
                resolve_extern(static_cast<Extern*>(node));
                return {.poisoned = false};
            case ASTNodeKind::Function:
                resolve_function(static_cast<Function*>(node));
                return {.poisoned = false};
            case ASTNodeKind::AssignmentStatement:
                return resolve_assignment_statement(static_cast<AssignmentStatement*>(node), SymbolId::invalid());
            case ASTNodeKind::ForStatement:
                return resolve_for_statement(static_cast<ForStatement*>(node));
            case ASTNodeKind::IfStatement:
                return resolve_if_statement(static_cast<IfStatement*>(node));
            case ASTNodeKind::ReturnStatement:
                return resolve_return_statement(static_cast<ReturnStatement*>(node));
            case ASTNodeKind::VariableDefinitionStatement:
                return resolve_variable_definition_statement(static_cast<VariableDefinitionStatement*>(node));
            case ASTNodeKind::BinaryExpression:
                return resolve_binary_expression(static_cast<BinaryExpression*>(node));
            case ASTNodeKind::CallExpression:
                return resolve_call_expression(static_cast<CallExpression*>(node));
            case ASTNodeKind::MemberExpression:
                return resolve_member_expression(static_cast<MemberExpression*>(node));
            case ASTNodeKind::ObjectInitializerExpression:
                return resolve_object_initializer_expression(static_cast<ObjectInitializerExpression*>(node));
            case ASTNodeKind::UnaryExpression:
                return resolve_unary_expression(static_cast<UnaryExpression*>(node));
            case ASTNodeKind::VariableExpression:
                return resolve_variable_expression(static_cast<VariableExpression*>(node), SymbolId::invalid());
        }

        KPL_ASSERT_UNREACHABLE("Missing name resolution implementation for node kind '{}'", node->node_kind);
    }

    void NameResolutionPass::resolve_extern(Extern* ext) const {
        KPL_ASSERT_NOT_NULLPTR(ext);
        KPL_ASSERT_NOT_NULLPTR(ext->prototype);
        KPL_ASSERT_THAT(ext->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());
        symbol_table.open_scope(module_id, ScopeKind::Function);
        const NameResolutionResult resolution_result = resolve_prototype(ext->prototype);
        symbol_table.close_scope(module_id);
        if (resolution_result.poisoned) {
            ext->node_kind = ASTNodeKind::Poison;
        }
    }

    void NameResolutionPass::resolve_function(Function* function) const {
        KPL_ASSERT_NOT_NULLPTR(function);
        KPL_ASSERT_NOT_NULLPTR(function->prototype);
        KPL_ASSERT_THAT(function->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());
        symbol_table.open_scope(module_id, ScopeKind::Function);
        const NameResolutionResult resolution_result = resolve_prototype(function->prototype);
        resolve_nodes(function->body.nodes);
        symbol_table.close_scope(module_id);
        if (resolution_result.poisoned) {
            function->node_kind = ASTNodeKind::Poison;
            return;
        }
    }

    NameResolutionResult NameResolutionPass::resolve_prototype(Prototype* prototype) const {
        KPL_ASSERT_NOT_NULLPTR(prototype);
        KPL_ASSERT_THAT(prototype->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());
        for (ParameterData& parameter_data : prototype->parameter_data) {
            KPL_ASSERT_THAT(parameter_data.type_id != TypeId::invalid());
            KPL_ASSERT_THAT(parameter_data.identifier_id != StringId::invalid());
            KPL_ASSERT_THAT(parameter_data.symbol_id == SymbolId::invalid());
            const auto identifier_type_symbol = resolve_type_identifier_to_type_symbol(parameter_data.identifier_id);
            if (identifier_type_symbol.has_value()) {
                const std::string message = std::format("Type name '{}' cannot be used as an identifier",
                    StringPool::get().lookup(parameter_data.identifier_id));
                diagnostic_sink.report(DiagnosticCode::TypeCannotBeUsedAsIdentifier, std::move(message), parameter_data.identifier_source_location);
                prototype->node_kind = ASTNodeKind::Poison;
                continue;
            }

            const auto symbol_id = symbol_table.create_variable(module_id, parameter_data.type_id, parameter_data.identifier_id);
            if (!symbol_id) {
                const Diagnostic& diagnostic = symbol_id.error();
                diagnostic_sink.report(diagnostic.code, diagnostic.message, parameter_data.identifier_source_location);
                prototype->node_kind = ASTNodeKind::Poison;
            } else {
                parameter_data.symbol_id = *symbol_id;
            }
        }
        return {.poisoned = prototype->node_kind == ASTNodeKind::Poison};
    }

    NameResolutionResult NameResolutionPass::resolve_assignment_statement(AssignmentStatement* statement, SymbolId variable_symbol_id) const {
        KPL_ASSERT_NOT_NULLPTR(statement);
        KPL_ASSERT_NOT_NULLPTR(statement->value_expression);
        KPL_ASSERT_THAT(statement->node_kind != ASTNodeKind::Poison);
        const NameResolutionResult assignment_target_nrr = std::visit(
            [this, statement, variable_symbol_id](auto& expression) -> NameResolutionResult {
                KPL_ASSERT_NOT_NULLPTR(expression);
                KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
                using ValueType = std::decay_t<decltype(expression)>;
                if constexpr (std::is_same_v<ValueType, VariableExpression*>) {
                    VariableExpression* variable_expression = static_cast<VariableExpression*>(expression);
                    return resolve_variable_expression(variable_expression, variable_symbol_id);
                } else if constexpr (std::is_same_v<ValueType, MemberExpression*>) {
                    const NameResolutionResult resolution_result = resolve_member_expression(expression);
                    if (!resolution_result.poisoned && std::holds_alternative<EnumMemberAccessData>(expression->access_data)) {
                        diagnostic_sink.report(DiagnosticCode::InvalidAssignment, "Cannot assign to an enum value", statement->source_location);
                        return {.poisoned = true};
                    }
                    return {.poisoned = false};
                }
                KPL_ASSERT_UNREACHABLE("Missing visit implementation for AssignmentTargetExpression '{}'", typeid(expression).name());
            },
            statement->assignment_target_expression);
        const NameResolutionResult value_nrr = resolve_node(statement->value_expression);
        if (assignment_target_nrr.poisoned || value_nrr.poisoned) {
            statement->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        return {.poisoned = false};
    }

    NameResolutionResult NameResolutionPass::resolve_for_statement(ForStatement* statement) const {
        KPL_ASSERT_NOT_NULLPTR(statement);
        KPL_ASSERT_NOT_NULLPTR(statement->loop_variable_definition);
        KPL_ASSERT_NOT_NULLPTR(statement->end_value);
        KPL_ASSERT_THAT(statement->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());
        symbol_table.open_scope(module_id, ScopeKind::Block);
        const NameResolutionResult definition_nrr = resolve_variable_definition_statement(statement->loop_variable_definition);
        const NameResolutionResult end_nrr = resolve_node(statement->end_value);
        NameResolutionResult step_nrr{.poisoned = false};
        if (statement->step_value != nullptr) {
            step_nrr = resolve_node(statement->step_value);
        }
        const NameResolutionResult body_nrr = resolve_nodes(statement->body.nodes);
        symbol_table.close_scope(module_id);

        if (definition_nrr.poisoned || end_nrr.poisoned || step_nrr.poisoned || body_nrr.poisoned) {
            statement->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        return {.poisoned = false};
    }

    NameResolutionResult NameResolutionPass::resolve_if_statement(IfStatement* statement) const {
        KPL_ASSERT_NOT_NULLPTR(statement);
        KPL_ASSERT_NOT_NULLPTR(statement->condition);
        KPL_ASSERT_THAT(statement->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());
        const NameResolutionResult condition_nrr = resolve_node(statement->condition);

        symbol_table.open_scope(module_id, ScopeKind::Block);
        const NameResolutionResult if_body_nrr = resolve_nodes(statement->if_body.nodes);
        symbol_table.close_scope(module_id);

        symbol_table.open_scope(module_id, ScopeKind::Block);
        const NameResolutionResult else_body_nrr = resolve_nodes(statement->else_body.nodes);
        symbol_table.close_scope(module_id);

        if (condition_nrr.poisoned || if_body_nrr.poisoned || else_body_nrr.poisoned) {
            statement->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        return {.poisoned = false};
    }

    NameResolutionResult NameResolutionPass::resolve_return_statement(ReturnStatement* statement) const {
        KPL_ASSERT_NOT_NULLPTR(statement);
        KPL_ASSERT_THAT(statement->node_kind != ASTNodeKind::Poison);
        if (statement->expression == nullptr) {
            return {.poisoned = false};
        }

        const NameResolutionResult resolution_result = resolve_node(statement->expression);
        if (resolution_result.poisoned) {
            statement->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        return {.poisoned = false};
    }

    NameResolutionResult NameResolutionPass::resolve_variable_definition_statement(VariableDefinitionStatement* statement) const {
        KPL_ASSERT_NOT_NULLPTR(statement);
        KPL_ASSERT_NOT_NULLPTR(statement->assignment_statement);
        KPL_ASSERT_THAT(statement->type_id == TypeId::invalid());
        KPL_ASSERT_THAT(statement->type_identifier.identifier_id != StringId::invalid());
        KPL_ASSERT_THAT(statement->identifier_id != StringId::invalid());
        KPL_ASSERT_THAT(statement->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());
        const AssignmentTargetExpression& assignment_target_expression = statement->assignment_statement->assignment_target_expression;
        KPL_ASSERT_THAT(std::holds_alternative<VariableExpression*>(assignment_target_expression));
        const VariableExpression* variable_expression = std::get<VariableExpression*>(assignment_target_expression);
        const auto identifier_type_symbol = resolve_type_identifier_to_type_symbol(statement->identifier_id);
        if (identifier_type_symbol.has_value()) {
            const std::string message = std::format("Type name '{}' cannot be used as an identifier", StringPool::get().lookup(statement->identifier_id));
            diagnostic_sink.report(DiagnosticCode::TypeCannotBeUsedAsIdentifier, std::move(message), variable_expression->source_location);
            statement->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }

        const auto type_symbol = resolve_type_identifier_to_type_symbol(statement->type_identifier.identifier_id, statement->type_identifier.module_path);
        if (!type_symbol.has_value()) {
            const Diagnostic& diagnostic = type_symbol.error();
            diagnostic_sink.report(diagnostic.code, std::move(diagnostic.message), get_full_type_source_location(statement->type_identifier));
            statement->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        KPL_ASSERT_NOT_NULLPTR(type_symbol.value());
        const TypeId type_id = type_symbol.value()->type_id;
        KPL_ASSERT_THAT(type_id != TypeId::invalid());
        statement->type_id = type_id;

        const auto symbol_id = symbol_table.create_variable(module_id, type_id, statement->identifier_id);
        if (!symbol_id) {
            const Diagnostic& diagnostic = symbol_id.error();
            diagnostic_sink.report(diagnostic.code, diagnostic.message, variable_expression->source_location);
            statement->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }

        const NameResolutionResult resolution_result = resolve_assignment_statement(statement->assignment_statement, symbol_id.value());
        if (resolution_result.poisoned) {
            statement->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        return {.poisoned = false};
    }

    NameResolutionResult NameResolutionPass::resolve_binary_expression(BinaryExpression* expression) const {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_NOT_NULLPTR(expression->lhs);
        KPL_ASSERT_NOT_NULLPTR(expression->rhs);
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        const NameResolutionResult lhs_nrr = resolve_node(expression->lhs);
        const NameResolutionResult rhs_nrr = resolve_node(expression->rhs);
        if (lhs_nrr.poisoned || rhs_nrr.poisoned) {
            expression->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        return {.poisoned = false};
    }

    NameResolutionResult NameResolutionPass::resolve_call_expression(CallExpression* expression) const {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->symbol_id == SymbolId::invalid());
        KPL_ASSERT_THAT(!expression->identifier_path.identifier_parts.empty());
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());

        // Right now this is fine because there are no member method calls
        // This won't work later on when the actual identifier path has to be resolved in case the method of another member is called
        const std::string callee_identifier = get_full_identifier_from_path(expression->identifier_path);

        // If the identifier resolves to a type, it's a cast
        const StringId callee_identifier_id = StringPool::get().store(callee_identifier);
        const auto callee_type_symbol = resolve_type_identifier_to_type_symbol(callee_identifier_id);
        const bool is_cast = callee_type_symbol.has_value();
        expression->cast_data.is_cast = is_cast;

        std::expected<std::vector<Symbol*>, Diagnostic> candidate_symbols;
        if (expression->module_path.identifier_parts.empty()) {
            if (is_cast) {
                candidate_symbols = symbol_table.find_symbols_of_kind(module_id, callee_identifier_id, SymbolKind::Type);
            } else {
                candidate_symbols = symbol_table.find_symbols_of_kind(module_id, callee_identifier_id, SymbolKind::Prototype);
            }
        } else {
            if (is_cast) {
                candidate_symbols = symbol_table.find_symbols_of_kind(module_id, expression->module_path, callee_identifier_id, SymbolKind::Type);
            } else {
                candidate_symbols = symbol_table.find_symbols_of_kind(module_id, expression->module_path, callee_identifier_id, SymbolKind::Prototype);
            }
        }

        if (!candidate_symbols.has_value()) {
            const Diagnostic diagnostic = candidate_symbols.error();
            if (diagnostic.code == DiagnosticCode::UnknownModule || diagnostic.code == DiagnosticCode::AmbiguousModulePath) {
                diagnostic_sink.report(diagnostic.code, std::move(diagnostic.message), expression->module_path.source_location);
            } else {
                diagnostic_sink.report(diagnostic.code, std::move(diagnostic.message), expression->source_location);
            }
            expression->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        if (candidate_symbols.value().empty()) {
            const std::string& identifier = StringPool::get().lookup(callee_identifier_id);
            diagnostic_sink.report(DiagnosticCode::UnknownSymbol, std::format("Call to unknown function '{}'", identifier), expression->source_location);
            expression->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }

        std::vector<SymbolId> candidate_symbol_ids;
        for (const Symbol* found_symbol : candidate_symbols.value()) {
            candidate_symbol_ids.push_back(found_symbol->id);
        }
        expression->candidate_symbol_ids = std::move(candidate_symbol_ids);

        for (Expression* argument : expression->arguments) {
            KPL_ASSERT_NOT_NULLPTR(argument);
            const NameResolutionResult resolution_result = resolve_node(argument);
            if (resolution_result.poisoned) {
                expression->node_kind = ASTNodeKind::Poison;
            }
        }
        return {.poisoned = expression->node_kind == ASTNodeKind::Poison};
    }

    NameResolutionResult NameResolutionPass::resolve_member_expression(MemberExpression* expression) const {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->object_symbol_id == SymbolId::invalid());
        KPL_ASSERT_THAT(std::holds_alternative<std::monostate>(expression->access_data));
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);

        // Search object symbol
        const std::vector<IdentifierPathPart>& member_path_parts = expression->member_path.identifier_parts;
        KPL_ASSERT_THAT(member_path_parts.size() > 1);
        const IdentifierPathPart& first_path_part = member_path_parts[0];
        KPL_ASSERT_THAT(first_path_part.identifier_id != StringId::invalid());
        const auto found_symbols = symbol_table.find_symbols_of_kinds(module_id, first_path_part.identifier_id, {SymbolKind::Variable, SymbolKind::Type});
        if (!found_symbols.has_value()) {
            const Diagnostic& diagnostic = found_symbols.error();
            diagnostic_sink.report(diagnostic.code, std::move(diagnostic.message), first_path_part.source_location);
            expression->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        if (found_symbols.value().empty()) {
            const std::string& identifier = StringPool::get().lookup(first_path_part.identifier_id);
            diagnostic_sink.report(DiagnosticCode::UnknownSymbol, std::format("Unknown symbol '{}'", identifier), first_path_part.source_location);
            expression->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }

        // Resolve member based on object kind
        KPL_ASSERT_THAT(found_symbols.value().size() == 1);
        const Symbol* object_symbol = found_symbols.value()[0];
        expression->object_symbol_id = object_symbol->id;
        KPL_ASSERT_THAT(object_symbol->type_id != TypeId::invalid());
        const Type* object_type = type_table.lookup(object_symbol->type_id);
        if (object_type->type_kind == TypeKind::Struct) {
            // Resolve struct member
            const StructType* struct_type = static_cast<const StructType*>(object_type);
            TypeId member_type_id;
            std::vector<StructMemberAccessData> member_access_data;
            for (size_t i = 1; i < member_path_parts.size(); i++) {
                const IdentifierPathPart& identifier_path_part = member_path_parts[i];
                KPL_ASSERT_THAT(identifier_path_part.identifier_id != StringId::invalid());
                const StructTypeMember* member = struct_type->find_member(identifier_path_part.identifier_id);
                if (member == nullptr) {
                    const std::string message = std::format("Unknown member '{}' on type '{}'",
                        StringPool::get().lookup(identifier_path_part.identifier_id),
                        *object_type);
                    diagnostic_sink.report(DiagnosticCode::UnknownMember, std::move(message), identifier_path_part.source_location);
                    expression->node_kind = ASTNodeKind::Poison;
                    return {.poisoned = true};
                }
                KPL_ASSERT_THAT(member->type_id != TypeId::invalid());
                member_access_data.push_back({
                    .struct_type_id = struct_type->id,
                    .member_index = struct_type->get_member_index(identifier_path_part.identifier_id),
                });
                member_type_id = member->type_id;

                Type* member_type = type_table.lookup(member->type_id);
                KPL_ASSERT_THAT(member_type->type_kind != TypeKind::Void);
                if (member_type->type_kind == TypeKind::Struct) {
                    struct_type = static_cast<StructType*>(member_type);
                } else if (i != member_path_parts.size() - 1) {
                    const std::string message = std::format("Member '{}' is of type '{}', which doesn't have any members",
                        StringPool::get().lookup(identifier_path_part.identifier_id),
                        *member_type);
                    diagnostic_sink.report(DiagnosticCode::InvalidMemberAccess, std::move(message), identifier_path_part.source_location);
                    expression->node_kind = ASTNodeKind::Poison;
                    return {.poisoned = true};
                }
            }

            KPL_ASSERT_THAT(member_type_id != TypeId::invalid());
            KPL_ASSERT_THAT(!member_access_data.empty());
            expression->member_type_id = member_type_id;
            expression->access_data = std::move(member_access_data);
            return {.poisoned = false};
        } else if (object_type->type_kind == TypeKind::Enum) {
            // Resolve enum member
            const IdentifierPathPart& member_path_part = member_path_parts[1];
            const EnumType* enum_type = static_cast<const EnumType*>(object_type);
            const auto it = enum_type->members.find(member_path_part.identifier_id);
            if (it == enum_type->members.end()) {
                const std::string message = std::format("Unknown enum value '{}' on enum '{}'",
                    StringPool::get().lookup(member_path_part.identifier_id),
                    *object_type);
                diagnostic_sink.report(DiagnosticCode::UnknownMember, std::move(message), member_path_part.source_location);
                expression->node_kind = ASTNodeKind::Poison;
                return {.poisoned = true};
            }
            if (member_path_parts.size() > 2) {
                const std::string message = std::format("Enum value '{}' doesn't have any members", StringPool::get().lookup(member_path_part.identifier_id));
                diagnostic_sink.report(DiagnosticCode::InvalidMemberAccess, std::move(message), member_path_parts[2].source_location);
                expression->node_kind = ASTNodeKind::Poison;
                return {.poisoned = true};
            }
            expression->member_type_id = object_type->id;
            expression->access_data = EnumMemberAccessData{
                .member_identifier_id = member_path_part.identifier_id,
                .underlying_type_id = enum_type->underlying_type_id,
            };
            return {.poisoned = false};
        }

        const std::string message = std::format("Symbol '{}' is of type '{}', which doesn't have any members",
            StringPool::get().lookup(first_path_part.identifier_id),
            *object_type);
        diagnostic_sink.report(DiagnosticCode::InvalidMemberAccess, std::move(message), first_path_part.source_location);
        expression->node_kind = ASTNodeKind::Poison;
        return {.poisoned = true};
    }

    NameResolutionResult NameResolutionPass::resolve_object_initializer_expression(ObjectInitializerExpression* expression) const {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        if (expression->type_identifier_id != StringId::invalid()) {
            const auto type_symbol = resolve_type_identifier_to_type_symbol(expression->type_identifier_id);
            if (!type_symbol.has_value()) {
                const Diagnostic& diagnostic = type_symbol.error();
                diagnostic_sink.report(diagnostic.code, std::move(diagnostic.message), expression->type_source_location);
                expression->node_kind = ASTNodeKind::Poison;
                return {.poisoned = true};
            }
            KPL_ASSERT_NOT_NULLPTR(type_symbol.value());
            KPL_ASSERT_THAT(type_symbol.value()->type_id != TypeId::invalid());
            expression->type_id = type_symbol.value()->type_id;
        }

        for (const MemberInitializerData& member_initializer_data : expression->member_initializers) {
            KPL_ASSERT_NOT_NULLPTR(member_initializer_data.value_expression);
            const NameResolutionResult resolution_result = resolve_node(member_initializer_data.value_expression);
            if (resolution_result.poisoned) {
                expression->node_kind = ASTNodeKind::Poison;
            }
        }
        return {.poisoned = expression->node_kind == ASTNodeKind::Poison};
    }

    NameResolutionResult NameResolutionPass::resolve_unary_expression(UnaryExpression* expression) const {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_NOT_NULLPTR(expression->expression);
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        const NameResolutionResult resolution_result = resolve_node(expression->expression);
        if (resolution_result.poisoned) {
            expression->node_kind = ASTNodeKind::Poison;
        }
        return resolution_result;
    }

    NameResolutionResult NameResolutionPass::resolve_variable_expression(VariableExpression* expression, SymbolId variable_symbol_id) const {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->symbol_id == SymbolId::invalid());
        KPL_ASSERT_THAT(expression->identifier_id != StringId::invalid());
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());
        const auto identifier_type_symbol = resolve_type_identifier_to_type_symbol(expression->identifier_id);
        if (identifier_type_symbol.has_value()) {
            const std::string message = std::format("Type name '{}' cannot be used as an identifier",
                StringPool::get().lookup(expression->identifier_id));
            diagnostic_sink.report(DiagnosticCode::TypeCannotBeUsedAsIdentifier, std::move(message), expression->source_location);
            expression->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }

        // If the symbol is already known (through a variable definition), we don't have to search for it
        // This avoids ambiguous symbol diagnostics for variable definitions
        if (variable_symbol_id != SymbolId::invalid()) {
            expression->symbol_id = variable_symbol_id;
            return {.poisoned = false};
        }

        const auto found_symbols = symbol_table.find_symbols_of_kind(module_id, expression->identifier_id, SymbolKind::Variable);
        if (!found_symbols.has_value()) {
            const Diagnostic diagnostic = found_symbols.error();
            diagnostic_sink.report(diagnostic.code, std::move(diagnostic.message), expression->source_location);
            expression->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        if (found_symbols.value().empty()) {
            const std::string& identifier = StringPool::get().lookup(expression->identifier_id);
            diagnostic_sink.report(DiagnosticCode::UnknownSymbol, std::format("Unknown symbol '{}'", identifier), expression->source_location);
            expression->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        KPL_ASSERT_THAT(found_symbols.value().size() == 1);
        const Symbol* variable_symbol = found_symbols.value()[0];
        const SymbolKind variable_symbol_kind = variable_symbol->get_symbol_kind();
        if (variable_symbol_kind != SymbolKind::Variable) {
            std::string variable_symbol_kind_identifier = std::format("{}", variable_symbol_kind);
            str_initial_to_lower_case(variable_symbol_kind_identifier);
            const std::string& identifier = StringPool::get().lookup(expression->identifier_id);
            const std::string message = std::format("Symbol '{}' is used as a variable, but it's a {}",
                identifier,
                std::move(variable_symbol_kind_identifier));
            diagnostic_sink.report(DiagnosticCode::InvalidSymbolUsage, std::move(message), expression->source_location);
            expression->node_kind = ASTNodeKind::Poison;
            return {.poisoned = true};
        }
        expression->symbol_id = variable_symbol->id;
        return {.poisoned = false};
    }

    // clang-format off
    std::expected<TypeSymbol*, Diagnostic> NameResolutionPass::resolve_type_identifier_to_type_symbol(StringId type_identifier_id,
        const std::optional<IdentifierPath>& module_path) const
    {
        // clang-format on
        KPL_ASSERT_THAT(module_id != ModuleId::invalid());
        KPL_ASSERT_THAT(type_identifier_id != StringId::invalid());
        const auto it = builtin_type_symbol_ids.find(type_identifier_id);
        if (it != builtin_type_symbol_ids.end()) {
            KPL_ASSERT_THAT(it->second != SymbolId::invalid());
            Symbol* symbol = symbol_table.lookup(it->second);
            KPL_ASSERT_THAT(symbol->get_symbol_kind() == SymbolKind::Type);
            return static_cast<TypeSymbol*>(symbol);
        }

        std::expected<std::vector<Symbol*>, Diagnostic> found_symbols;
        if (module_path.has_value()) {
            found_symbols = symbol_table.find_symbols_of_kind(module_id, module_path.value(), type_identifier_id, SymbolKind::Type);
        } else {
            found_symbols = symbol_table.find_symbols_of_kind(module_id, type_identifier_id, SymbolKind::Type);
        }
        if (!found_symbols.has_value()) {
            return std::unexpected(std::move(found_symbols.error()));
        }
        if (found_symbols.value().empty()) {
            const std::string& type_name = StringPool::get().lookup(type_identifier_id);
            std::string message = std::format("Unknown type '{}'", type_name);
            if (module_path.has_value()) {
                message += std::format(" in module '{}'", get_full_identifier_from_path(module_path.value()));
            }
            return std::unexpected(Diagnostic{.code = DiagnosticCode::UnknownType, .message = std::move(message)});
        }
        KPL_ASSERT_THAT(found_symbols.value().size() == 1); // If multiple types were found it would have been reported as a diagnostic
        Symbol* type_symbol = found_symbols.value()[0];
        const SymbolKind type_symbol_kind = type_symbol->get_symbol_kind();
        if (type_symbol_kind != SymbolKind::Type) {
            const std::string& type_identifier = StringPool::get().lookup(type_identifier_id);
            return std::unexpected(Diagnostic{
                .code = DiagnosticCode::UnknownType,
                .message = std::format("{} '{}' cannot be used as a type", type_symbol_kind, type_identifier),
            });
        }
        KPL_ASSERT_THAT(type_symbol->type_id != TypeId::invalid());
        return static_cast<TypeSymbol*>(type_symbol);
    }

}

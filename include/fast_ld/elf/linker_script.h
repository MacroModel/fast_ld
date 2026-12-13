#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "../core/arena_pool.h"
#include "../core/input_engine.h"
#include "elf_types.h"

namespace fast_ld::elf
{

/// @brief Wildcard pattern matcher supporting `*` and `?` for `SECTIONS` input section globs and `VERSION` scripts!
[[nodiscard]] inline constexpr bool wildcard_match(::std::string_view pattern, ::std::string_view text) noexcept
{
	::std::size_t pi{};
	::std::size_t ti{};
	::std::size_t star_pi{::std::string_view::npos};
	::std::size_t star_ti{};
	while (ti < text.size())
	{
		if (pi < pattern.size() && (pattern[pi] == '?' || pattern[pi] == text[ti]))
		{
			++pi;
			++ti;
		}
		else if (pi < pattern.size() && pattern[pi] == '*')
		{
			star_pi = pi++;
			star_ti = ti;
		}
		else if (star_pi != ::std::string_view::npos)
		{
			pi = star_pi + 1u;
			ti = ++star_ti;
		}
		else
		{
			return false;
		}
	}
	while (pi < pattern.size() && pattern[pi] == '*')
	{
		++pi;
	}
	return pi == pattern.size();
}

struct script_input_item
{
	::std::string_view path_or_lib{};
	bool is_lib_flag{}; // `-lfoo` inside INPUT(-lfoo)
	bool as_needed{};
};

struct version_pattern_rule
{
	::std::string_view pattern{};
	::std::uint16_t ver_index{VER_NDX_GLOBAL_V};
	bool is_local{};
	bool is_exact{};
};

struct version_node_def
{
	::std::string_view name{};
	::std::string_view parent{};
	::std::uint16_t index{};
};

struct script_memory_region
{
	::std::string_view name{};
	::std::uint64_t origin{};
	::std::uint64_t length{};
	::std::uint32_t flags{};
};

enum class script_cmd_kind : ::std::uint_least8_t
{
	input_section_rule = 0, // `*(.text .text.*)` or `KEEP(*(.init))`
	symbol_assignment = 1,  // `_stext = .;` or `PROVIDE(foo = ALIGN(16));`
	byte_data_emit = 2      // `BYTE(...)`, `SHORT(...)`, `LONG(...)`, `QUAD(...)`
};

struct script_section_item
{
	script_cmd_kind kind{script_cmd_kind::input_section_rule};
	bool keep{};
	bool provide{};
	bool hidden{};
	::std::uint8_t data_width{};
	::std::string_view file_glob{"*"};
	::fast_ld::core::fld_vec<::std::string_view> section_globs{};
	::std::string_view lhs_symbol{};
	::fast_ld::core::fld_vec<::std::string_view> expr_tokens{};
};

struct script_output_section_cmd
{
	bool is_assignment_only{}; // Top-level `. = 0x80000000;` or `foo = .;` inside `SECTIONS`
	bool is_discard{};         // `/DISCARD/ : { ... }`
	bool is_noload{};          // `(NOLOAD)`
	::std::string_view name{};
	::fast_ld::core::fld_vec<::std::string_view> addr_expr{};
	::fast_ld::core::fld_vec<::std::string_view> align_expr{};
	::std::string_view memory_region{};
	::std::string_view lma_region{};
	script_section_item top_assignment{};
	::fast_ld::core::fld_vec<script_section_item> items{};
};

struct parsed_linker_script
{
	::std::string_view output_format{};
	::std::string_view entry_symbol{};
	::fast_ld::core::fld_vec<::std::string_view> search_dirs{};
	::fast_ld::core::fld_vec<::std::string_view> extern_undefs{};
	::fast_ld::core::fld_vec<script_input_item> inputs{};
	::fast_ld::core::fld_vec<version_node_def> version_nodes{};
	::fast_ld::core::fld_vec<version_pattern_rule> version_rules{};
	::fast_ld::core::fld_vec<script_memory_region> memory_regions{};
	::fast_ld::core::fld_vec<script_output_section_cmd> sections_cmds{};
	::fast_ld::core::fld_vec<script_section_item> global_assignments{};
	bool has_sections_block{};
};

namespace script_detail
{

[[nodiscard]] inline constexpr bool is_ws(char c) noexcept
{
	return static_cast<unsigned char>(c) <= 0x20u;
}

[[nodiscard]] inline constexpr bool is_single_punct(char c) noexcept
{
	return c == '(' || c == ')' || c == '{' || c == '}' || c == ';' || c == ',' || c == ':';
}

inline void tokenize_linker_script(
	::std::string_view src,
	::fast_ld::core::fld_vec<::std::string_view> &tokens)
{
	::std::size_t i{};
	::std::size_t const n{src.size()};
	while (i < n)
	{
		if (is_ws(src[i]))
		{
			++i;
			continue;
		}
		if (i + 1u < n && src[i] == '/' && src[i + 1u] == '*')
		{
			i += 2u;
			while (i + 1u < n && !(src[i] == '*' && src[i + 1u] == '/'))
			{
				++i;
			}
			i = (i + 1u < n) ? (i + 2u) : n;
			continue;
		}
		if (src[i] == '#' || (i + 1u < n && src[i] == '/' && src[i + 1u] == '/'))
		{
			while (i < n && src[i] != '\n')
			{
				++i;
			}
			continue;
		}
		if (src[i] == '"')
		{
			::std::size_t const beg{++i};
			while (i < n && src[i] != '"')
			{
				++i;
			}
			tokens.push_back(src.substr(beg, i - beg));
			if (i < n)
			{
				++i;
			}
			continue;
		}
		if (i + 1u < n && ((src[i] == '<' && src[i + 1u] == '<') ||
						   (src[i] == '>' && src[i + 1u] == '>') ||
						   (src[i] == '+' && src[i + 1u] == '=') ||
						   (src[i] == '=' && src[i + 1u] == '=') ||
						   (src[i] == '!' && src[i + 1u] == '=')))
		{
			tokens.push_back(src.substr(i, 2u));
			i += 2u;
			continue;
		}
		if (is_single_punct(src[i]) || src[i] == '=' || src[i] == '+' || src[i] == '>' ||
			src[i] == '<' || src[i] == '&' || src[i] == '|' || src[i] == '~')
		{
			// Note: `-` or `/` or `*` can start `-lfoo`, `/lib/libc.so.6`, `/DISCARD/`, or `*(.text*)`!
			tokens.push_back(src.substr(i, 1u));
			++i;
			continue;
		}
		// Special case: standalone `*` before `(` (like `*(.text)`) or standalone `-` surrounded by spaces
		if (src[i] == '*' && i + 1u < n && src[i + 1u] == '(')
		{
			tokens.push_back(src.substr(i, 1u));
			++i;
			continue;
		}
		::std::size_t const beg{i};
		while (i < n && !is_ws(src[i]) && !is_single_punct(src[i]) &&
			   src[i] != '=' && src[i] != '"' && src[i] != '>')
		{
			if (i + 1u < n && src[i] == '/' && src[i + 1u] == '*')
			{
				break;
			}
			++i;
		}
		tokens.push_back(src.substr(beg, i - beg));
	}
}

[[nodiscard]] inline bool parse_uint_literal(::std::string_view tok, ::std::uint64_t &out) noexcept
{
	if (tok.empty())
	{
		return false;
	}
	::std::uint64_t mult{1u};
	if (tok.back() == 'K' || tok.back() == 'k')
	{
		mult = 1024ULL;
		tok.remove_suffix(1u);
	}
	else if (tok.back() == 'M' || tok.back() == 'm')
	{
		mult = 1024ULL * 1024ULL;
		tok.remove_suffix(1u);
	}
	else if (tok.back() == 'G' || tok.back() == 'g')
	{
		mult = 1024ULL * 1024ULL * 1024ULL;
		tok.remove_suffix(1u);
	}
	if (tok.empty())
	{
		return false;
	}
	unsigned base{10u};
	if (tok.size() > 2u && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X'))
	{
		base = 16u;
		tok.remove_prefix(2u);
	}
	::std::uint64_t v{};
	for (char c : tok)
	{
		unsigned d{};
		if (c >= '0' && c <= '9')
		{
			d = static_cast<unsigned>(c - '0');
		}
		else if (base == 16u && c >= 'a' && c <= 'f')
		{
			d = static_cast<unsigned>(c - 'a' + 10);
		}
		else if (base == 16u && c >= 'A' && c <= 'F')
		{
			d = static_cast<unsigned>(c - 'A' + 10);
		}
		else
		{
			return false;
		}
		v = v * base + d;
	}
	out = v * mult;
	return true;
}

inline void parse_input_list(
	::fast_ld::core::fld_vec<::std::string_view> const &toks,
	::std::size_t &pos,
	bool as_needed,
	parsed_linker_script &out)
{
	if (pos < toks.size() && toks[pos] == "(")
	{
		++pos;
	}
	while (pos < toks.size() && toks[pos] != ")")
	{
		::std::string_view const t{toks[pos++]};
		if (t == ",")
		{
			continue;
		}
		if (t == "AS_NEEDED")
		{
			parse_input_list(toks, pos, true, out);
			continue;
		}
		if (t.starts_with("-l"))
		{
			out.inputs.push_back(script_input_item{t.substr(2u), true, as_needed});
		}
		else if (t == "=")
		{
			continue;
		}
		else
		{
			out.inputs.push_back(script_input_item{t, false, as_needed});
		}
	}
	if (pos < toks.size() && toks[pos] == ")")
	{
		++pos;
	}
}

inline void parse_version_block(
	::fast_ld::core::fld_vec<::std::string_view> const &toks,
	::std::size_t &pos,
	parsed_linker_script &out)
{
	if (pos < toks.size() && toks[pos] == "{")
	{
		++pos;
	}
	::std::uint16_t next_ver_idx{static_cast<::std::uint16_t>(2u + out.version_nodes.size())};

	auto parse_node_body = [&](::std::uint16_t ver_idx) {
		bool is_local{false};
		while (pos < toks.size() && toks[pos] != "}")
		{
			::std::string_view const t{toks[pos++]};
			if (t == "global" || t == "global:")
			{
				if (pos < toks.size() && toks[pos] == ":")
				{
					++pos;
				}
				is_local = false;
				continue;
			}
			if (t == "local" || t == "local:")
			{
				if (pos < toks.size() && toks[pos] == ":")
				{
					++pos;
				}
				is_local = true;
				continue;
			}
			if (t == "extern")
			{
				// `extern "C++" { ... };`
				if (pos < toks.size() && (toks[pos] == "C++" || toks[pos] == "C"))
				{
					++pos;
				}
				if (pos < toks.size() && toks[pos] == "{")
				{
					++pos;
					while (pos < toks.size() && toks[pos] != "}")
					{
						::std::string_view const pat{toks[pos++]};
						if (pat == ";")
						{
							continue;
						}
						bool const has_wild{pat.find('*') != ::std::string_view::npos ||
											pat.find('?') != ::std::string_view::npos};
						out.version_rules.push_back(version_pattern_rule{
							pat, is_local ? VER_NDX_LOCAL_V : ver_idx, is_local, !has_wild});
					}
					if (pos < toks.size() && toks[pos] == "}")
					{
						++pos;
					}
				}
				continue;
			}
			if (t == ";" || t == ":")
			{
				continue;
			}
			bool const has_wild{t.find('*') != ::std::string_view::npos ||
								t.find('?') != ::std::string_view::npos};
			out.version_rules.push_back(version_pattern_rule{
				t, is_local ? VER_NDX_LOCAL_V : ver_idx, is_local, !has_wild});
		}
		if (pos < toks.size() && toks[pos] == "}")
		{
			++pos;
		}
	};

	while (pos < toks.size() && toks[pos] != "}")
	{
		if (pos + 1u < toks.size() && toks[pos + 1u] == "{")
		{
			::std::string_view const ver_name{toks[pos]};
			pos += 2u; // skip `VER_1.0` and `{`
			::std::uint16_t const idx{next_ver_idx++};
			parse_node_body(idx);
			::std::string_view parent{};
			if (pos < toks.size() && toks[pos] != ";")
			{
				parent = toks[pos++];
			}
			if (pos < toks.size() && toks[pos] == ";")
			{
				++pos;
			}
			out.version_nodes.push_back(version_node_def{ver_name, parent, idx});
		}
		else
		{
			// Anonymous version block `{ global: ...; local: *; };`
			if (toks[pos] == "{")
			{
				++pos;
			}
			parse_node_body(VER_NDX_GLOBAL_V);
			if (pos < toks.size() && toks[pos] == ";")
			{
				++pos;
			}
			break;
		}
	}
	if (pos < toks.size() && toks[pos] == "}")
	{
		++pos;
	}
	if (pos < toks.size() && toks[pos] == ";")
	{
		++pos;
	}
}

inline void parse_memory_block(
	::fast_ld::core::fld_vec<::std::string_view> const &toks,
	::std::size_t &pos,
	parsed_linker_script &out)
{
	if (pos < toks.size() && toks[pos] == "{")
	{
		++pos;
	}
	while (pos < toks.size() && toks[pos] != "}")
	{
		script_memory_region reg{};
		reg.name = toks[pos++];
		if (pos < toks.size() && toks[pos] == "(")
		{
			++pos;
			while (pos < toks.size() && toks[pos] != ")")
			{
				for (char c : toks[pos])
				{
					if (c == 'r' || c == 'R')
					{
						reg.flags |= PF_R_V;
					}
					else if (c == 'w' || c == 'W')
					{
						reg.flags |= PF_W_V;
					}
					else if (c == 'x' || c == 'X')
					{
						reg.flags |= PF_X_V;
					}
				}
				++pos;
			}
			if (pos < toks.size() && toks[pos] == ")")
			{
				++pos;
			}
		}
		if (pos < toks.size() && toks[pos] == ":")
		{
			++pos;
		}
		while (pos < toks.size() && toks[pos] != "}" &&
			   (toks[pos] == "ORIGIN" || toks[pos] == "org" || toks[pos] == "o" ||
				toks[pos] == "LENGTH" || toks[pos] == "len" || toks[pos] == "l" || toks[pos] == ","))
		{
			::std::string_view const kw{toks[pos++]};
			if (kw == ",")
			{
				continue;
			}
			if (pos < toks.size() && toks[pos] == "=")
			{
				++pos;
			}
			if (pos < toks.size())
			{
				::std::uint64_t val{};
				(void)parse_uint_literal(toks[pos++], val);
				if (kw == "ORIGIN" || kw == "org" || kw == "o")
				{
					reg.origin = val;
				}
				else
				{
					reg.length = val;
				}
			}
		}
		out.memory_regions.push_back(reg);
	}
	if (pos < toks.size() && toks[pos] == "}")
	{
		++pos;
	}
}

inline void collect_expr_until_semicolon(
	::fast_ld::core::fld_vec<::std::string_view> const &toks,
	::std::size_t &pos,
	::fast_ld::core::fld_vec<::std::string_view> &expr)
{
	int paren_depth{};
	while (pos < toks.size())
	{
		::std::string_view const t{toks[pos]};
		if (paren_depth == 0 && (t == ";" || t == "}" || t == "{"))
		{
			break;
		}
		if (t == "(")
		{
			++paren_depth;
		}
		else if (t == ")")
		{
			if (paren_depth == 0)
			{
				break;
			}
			--paren_depth;
		}
		expr.push_back(t);
		++pos;
	}
	if (pos < toks.size() && toks[pos] == ";")
	{
		++pos;
	}
}

[[nodiscard]] inline bool try_parse_assignment_item(
	::fast_ld::core::fld_vec<::std::string_view> const &toks,
	::std::size_t &pos,
	script_section_item &out_item)
{
	if (pos < toks.size() && (toks[pos] == "PROVIDE" || toks[pos] == "PROVIDE_HIDDEN" || toks[pos] == "HIDDEN"))
	{
		::std::string_view const kw{toks[pos++]};
		out_item = script_section_item{};
		out_item.kind = script_cmd_kind::symbol_assignment;
		out_item.provide = (kw == "PROVIDE" || kw == "PROVIDE_HIDDEN");
		out_item.hidden = (kw == "PROVIDE_HIDDEN" || kw == "HIDDEN");
		if (pos < toks.size() && toks[pos] == "(")
		{
			++pos;
		}
		if (pos < toks.size())
		{
			out_item.lhs_symbol = toks[pos++];
		}
		if (pos < toks.size() && toks[pos] == "=")
		{
			++pos;
		}
		collect_expr_until_semicolon(toks, pos, out_item.expr_tokens);
		if (pos < toks.size() && toks[pos] == ")")
		{
			++pos;
		}
		if (pos < toks.size() && toks[pos] == ";")
		{
			++pos;
		}
		return true;
	}
	if (pos + 1u < toks.size() && (toks[pos + 1u] == "=" || toks[pos + 1u] == "+="))
	{
		out_item = script_section_item{};
		out_item.kind = script_cmd_kind::symbol_assignment;
		out_item.lhs_symbol = toks[pos];
		bool const is_plus_eq{toks[pos + 1u] == "+="};
		pos += 2u;
		if (is_plus_eq)
		{
			out_item.expr_tokens.push_back(out_item.lhs_symbol);
			out_item.expr_tokens.push_back("+");
		}
		collect_expr_until_semicolon(toks, pos, out_item.expr_tokens);
		return true;
	}
	return false;
}

inline void parse_sections_block(
	::fast_ld::core::fld_vec<::std::string_view> const &toks,
	::std::size_t &pos,
	parsed_linker_script &out)
{
	out.has_sections_block = true;
	if (pos < toks.size() && toks[pos] == "{")
	{
		++pos;
	}
	while (pos < toks.size() && toks[pos] != "}")
	{
		if (toks[pos] == ";")
		{
			++pos;
			continue;
		}
		script_section_item assign{};
		if (try_parse_assignment_item(toks, pos, assign))
		{
			script_output_section_cmd cmd{};
			cmd.is_assignment_only = true;
			cmd.top_assignment = ::std::move(assign);
			out.sections_cmds.push_back(::std::move(cmd));
			continue;
		}

		// Output section definition: `.text [addr_expr] [(NOLOAD)] : [ALIGN(expr)] { ... } [> REGION] [AT > LMA]`
		script_output_section_cmd sec{};
		sec.name = toks[pos++];
		sec.is_discard = (sec.name == "/DISCARD/");

		while (pos < toks.size() && toks[pos] != ":" && toks[pos] != "{" && toks[pos] != "}")
		{
			if (toks[pos] == "(" && pos + 2u < toks.size() && toks[pos + 1u] == "NOLOAD" && toks[pos + 2u] == ")")
			{
				sec.is_noload = true;
				pos += 3u;
				continue;
			}
			sec.addr_expr.push_back(toks[pos++]);
		}
		if (pos < toks.size() && toks[pos] == ":")
		{
			++pos;
		}
		while (pos < toks.size() && toks[pos] != "{" && toks[pos] != "}")
		{
			if (toks[pos] == "ALIGN" && pos + 1u < toks.size() && toks[pos + 1u] == "(")
			{
				pos += 2u;
				int d{1};
				while (pos < toks.size() && d > 0)
				{
					if (toks[pos] == "(")
					{
						++d;
					}
					else if (toks[pos] == ")")
					{
						if (--d == 0)
						{
							++pos;
							break;
						}
					}
					sec.align_expr.push_back(toks[pos++]);
				}
			}
			else
			{
				++pos;
			}
		}

		if (pos < toks.size() && toks[pos] == "{")
		{
			++pos;
			while (pos < toks.size() && toks[pos] != "}")
			{
				if (toks[pos] == ";")
				{
					++pos;
					continue;
				}
				script_section_item inner_assign{};
				if (try_parse_assignment_item(toks, pos, inner_assign))
				{
					sec.items.push_back(::std::move(inner_assign));
					continue;
				}
				if (toks[pos] == "BYTE" || toks[pos] == "SHORT" || toks[pos] == "LONG" || toks[pos] == "QUAD")
				{
					script_section_item di{};
					di.kind = script_cmd_kind::byte_data_emit;
					di.data_width = (toks[pos] == "BYTE") ? 1u : (toks[pos] == "SHORT" ? 2u : (toks[pos] == "LONG" ? 4u : 8u));
					++pos;
					if (pos < toks.size() && toks[pos] == "(")
					{
						++pos;
					}
					collect_expr_until_semicolon(toks, pos, di.expr_tokens);
					if (pos < toks.size() && toks[pos] == ")")
					{
						++pos;
					}
					sec.items.push_back(::std::move(di));
					continue;
				}

				bool keep{};
				if (toks[pos] == "KEEP")
				{
					keep = true;
					++pos;
					if (pos < toks.size() && toks[pos] == "(")
					{
						++pos;
					}
				}
				// Input section rule: `<file_glob> ( <sec_glob1> <sec_glob2> ... )`
				if (pos < toks.size() && toks[pos] != "}" && toks[pos] != ")")
				{
					script_section_item rule{};
					rule.kind = script_cmd_kind::input_section_rule;
					rule.keep = keep;
					rule.file_glob = toks[pos++];
					if (rule.file_glob == "SORT" || rule.file_glob == "SORT_BY_NAME" ||
						rule.file_glob == "SORT_BY_INIT_PRIORITY")
					{
						if (pos < toks.size() && toks[pos] == "(")
						{
							++pos;
						}
						if (pos < toks.size())
						{
							rule.file_glob = toks[pos++];
						}
					}
					if (pos < toks.size() && toks[pos] == "(")
					{
						++pos;
						int inner_p{1};
						while (pos < toks.size() && inner_p > 0)
						{
							if (toks[pos] == "(")
							{
								++inner_p;
								++pos;
							}
							else if (toks[pos] == ")")
							{
								--inner_p;
								++pos;
							}
							else if (toks[pos] == "SORT" || toks[pos] == "SORT_BY_NAME" ||
									 toks[pos] == "SORT_BY_INIT_PRIORITY" || toks[pos] == "SORT_BY_ALIGNMENT")
							{
								++pos;
							}
							else
							{
								rule.section_globs.push_back(toks[pos++]);
							}
						}
					}
					if (keep && pos < toks.size() && toks[pos] == ")")
					{
						++pos;
					}
					if (!rule.section_globs.empty())
					{
						sec.items.push_back(::std::move(rule));
					}
				}
				else
				{
					++pos;
				}
			}
			if (pos < toks.size() && toks[pos] == "}")
			{
				++pos;
			}
		}

		// Optional trailer: `> REGION`, `AT > LMA_REGION`, `:phdr`
		while (pos < toks.size() && (toks[pos] == ">" || toks[pos] == "AT" || toks[pos] == ":"))
		{
			if (toks[pos] == ">")
			{
				++pos;
				if (pos < toks.size())
				{
					sec.memory_region = toks[pos++];
				}
			}
			else if (toks[pos] == "AT")
			{
				++pos;
				if (pos < toks.size() && toks[pos] == ">")
				{
					++pos;
					if (pos < toks.size())
					{
						sec.lma_region = toks[pos++];
					}
				}
				else if (pos < toks.size() && toks[pos] == "(")
				{
					++pos;
					int d{1};
					while (pos < toks.size() && d > 0)
					{
						if (toks[pos] == "(")
						{
							++d;
						}
						else if (toks[pos] == ")")
						{
							--d;
						}
						++pos;
					}
				}
			}
			else if (toks[pos] == ":")
			{
				++pos;
				if (pos < toks.size())
				{
					++pos; // skip phdr name
				}
			}
		}
		out.sections_cmds.push_back(::std::move(sec));
	}
	if (pos < toks.size() && toks[pos] == "}")
	{
		++pos;
	}
}

} // namespace script_detail

/// @brief Parses a full GNU `ld` / `lld` linker script (`INPUT`, `GROUP`, `AS_NEEDED`, `ENTRY`, `SEARCH_DIR`,
///        `VERSION`, `MEMORY`, `SECTIONS`, `KEEP`, `ALIGN`, `PROVIDE`, and standalone `--version-script`!).
inline void parse_linker_script_text(::std::string_view text, parsed_linker_script &out, bool is_pure_version_script = false)
{
	::fast_ld::core::fld_vec<::std::string_view> toks{};
	script_detail::tokenize_linker_script(text, toks);
	::std::size_t pos{};
	if (is_pure_version_script)
	{
		script_detail::parse_version_block(toks, pos, out);
		return;
	}

	while (pos < toks.size())
	{
		::std::string_view const t{toks[pos]};
		if (t == ";")
		{
			++pos;
			continue;
		}
		if (t == "OUTPUT_FORMAT")
		{
			++pos;
			if (pos < toks.size() && toks[pos] == "(")
			{
				++pos;
				if (pos < toks.size() && toks[pos] != ")")
				{
					out.output_format = toks[pos];
				}
				while (pos < toks.size() && toks[pos] != ")")
				{
					++pos;
				}
				if (pos < toks.size())
				{
					++pos;
				}
			}
			continue;
		}
		if (t == "OUTPUT_ARCH")
		{
			++pos;
			if (pos < toks.size() && toks[pos] == "(")
			{
				while (pos < toks.size() && toks[pos] != ")")
				{
					++pos;
				}
				if (pos < toks.size())
				{
					++pos;
				}
			}
			continue;
		}
		if (t == "ENTRY")
		{
			++pos;
			if (pos < toks.size() && toks[pos] == "(")
			{
				++pos;
				if (pos < toks.size() && toks[pos] != ")")
				{
					out.entry_symbol = toks[pos++];
				}
				if (pos < toks.size() && toks[pos] == ")")
				{
					++pos;
				}
			}
			continue;
		}
		if (t == "SEARCH_DIR")
		{
			++pos;
			if (pos < toks.size() && toks[pos] == "(")
			{
				++pos;
				if (pos < toks.size() && toks[pos] != ")")
				{
					::std::string_view sd{toks[pos++]};
					if (sd.starts_with("="))
					{
						sd.remove_prefix(1u);
					}
					out.search_dirs.push_back(sd);
				}
				if (pos < toks.size() && toks[pos] == ")")
				{
					++pos;
				}
			}
			continue;
		}
		if (t == "EXTERN")
		{
			++pos;
			if (pos < toks.size() && toks[pos] == "(")
			{
				++pos;
				while (pos < toks.size() && toks[pos] != ")")
				{
					if (toks[pos] != ",")
					{
						out.extern_undefs.push_back(toks[pos]);
					}
					++pos;
				}
				if (pos < toks.size())
				{
					++pos;
				}
			}
			continue;
		}
		if (t == "INPUT" || t == "GROUP")
		{
			++pos;
			script_detail::parse_input_list(toks, pos, false, out);
			continue;
		}
		if (t == "AS_NEEDED")
		{
			++pos;
			script_detail::parse_input_list(toks, pos, true, out);
			continue;
		}
		if (t == "VERSION")
		{
			++pos;
			script_detail::parse_version_block(toks, pos, out);
			continue;
		}
		if (t == "MEMORY")
		{
			++pos;
			script_detail::parse_memory_block(toks, pos, out);
			continue;
		}
		if (t == "SECTIONS")
		{
			++pos;
			script_detail::parse_sections_block(toks, pos, out);
			continue;
		}
		if (t == "PHDRS")
		{
			++pos;
			if (pos < toks.size() && toks[pos] == "{")
			{
				++pos;
				while (pos < toks.size() && toks[pos] != "}")
				{
					++pos;
				}
				if (pos < toks.size())
				{
					++pos;
				}
			}
			continue;
		}
		script_section_item assign{};
		if (script_detail::try_parse_assignment_item(toks, pos, assign))
		{
			out.global_assignments.push_back(::std::move(assign));
			continue;
		}
		++pos;
	}
}

/// @brief Evaluates linker script arithmetic expressions (`+`, `-`, `*`, `/`, `&`, `|`, `<<`, `>>`, `.`, `ALIGN(...)`,
///        `ADDR(...)`, `SIZEOF(...)`, `DEFINED(...)`, hex/dec/K/M literals, and symbol lookups)!
template <typename SymLookupFn, typename SecLookupFn>
[[nodiscard]] inline ::std::uint64_t evaluate_script_expr(
	::std::string_view const *toks,
	::std::size_t n,
	::std::uint64_t dot_addr,
	SymLookupFn &&sym_lookup,
	SecLookupFn &&sec_lookup) noexcept
{
	struct parser_ctx
	{
		::std::string_view const *t;
		::std::size_t count;
		::std::size_t idx{};
		::std::uint64_t dot;
		SymLookupFn &sym_fn;
		SecLookupFn &sec_fn;

		::std::uint64_t parse_expr() noexcept
		{
			return parse_bitor();
		}

		::std::uint64_t parse_bitor() noexcept
		{
			::std::uint64_t lhs{parse_bitand()};
			while (idx < count && t[idx] == "|")
			{
				++idx;
				lhs |= parse_bitand();
			}
			return lhs;
		}

		::std::uint64_t parse_bitand() noexcept
		{
			::std::uint64_t lhs{parse_shift()};
			while (idx < count && t[idx] == "&")
			{
				++idx;
				lhs &= parse_shift();
			}
			return lhs;
		}

		::std::uint64_t parse_shift() noexcept
		{
			::std::uint64_t lhs{parse_add()};
			while (idx < count && (t[idx] == "<<" || t[idx] == ">>"))
			{
				bool const shl{t[idx++] == "<<"};
				::std::uint64_t const rhs{parse_add() & 63u};
				lhs = shl ? (lhs << rhs) : (lhs >> rhs);
			}
			return lhs;
		}

		::std::uint64_t parse_add() noexcept
		{
			::std::uint64_t lhs{parse_mul()};
			while (idx < count && (t[idx] == "+" || t[idx] == "-"))
			{
				bool const add{t[idx++] == "+"};
				::std::uint64_t const rhs{parse_mul()};
				lhs = add ? (lhs + rhs) : (lhs - rhs);
			}
			return lhs;
		}

		::std::uint64_t parse_mul() noexcept
		{
			::std::uint64_t lhs{parse_primary()};
			while (idx < count && (t[idx] == "*" || t[idx] == "/"))
			{
				bool const mul{t[idx++] == "*"};
				::std::uint64_t const rhs{parse_primary()};
				if (mul)
				{
					lhs *= rhs;
				}
				else if (rhs != 0u)
				{
					lhs /= rhs;
				}
			}
			return lhs;
		}

		::std::uint64_t parse_primary() noexcept
		{
			if (idx >= count)
			{
				return 0u;
			}
			::std::string_view const cur{t[idx++]};
			if (cur == ".")
			{
				return dot;
			}
			if (cur == "~")
			{
				return ~parse_primary();
			}
			if (cur == "-")
			{
				return 0ULL - parse_primary();
			}
			if (cur == "(")
			{
				::std::uint64_t const v{parse_expr()};
				if (idx < count && t[idx] == ")")
				{
					++idx;
				}
				return v;
			}
			if (cur == "ALIGN" && idx < count && t[idx] == "(")
			{
				++idx;
				::std::uint64_t const a1{parse_expr()};
				if (idx < count && t[idx] == ",")
				{
					++idx;
					::std::uint64_t const a2{parse_expr()};
					if (idx < count && t[idx] == ")")
					{
						++idx;
					}
					return ::fast_ld::core::align_up(a1, a2);
				}
				if (idx < count && t[idx] == ")")
				{
					++idx;
				}
				return ::fast_ld::core::align_up(dot, a1);
			}
			if ((cur == "ADDR" || cur == "LOADADDR" || cur == "SIZEOF") && idx < count && t[idx] == "(")
			{
				++idx;
				::std::string_view sec_nm{};
				if (idx < count && t[idx] != ")")
				{
					sec_nm = t[idx++];
				}
				if (idx < count && t[idx] == ")")
				{
					++idx;
				}
				auto const [addr, sz]{sec_fn(sec_nm)};
				return (cur == "SIZEOF") ? sz : addr;
			}
			if (cur == "DEFINED" && idx < count && t[idx] == "(")
			{
				++idx;
				::std::string_view sym_nm{};
				if (idx < count && t[idx] != ")")
				{
					sym_nm = t[idx++];
				}
				if (idx < count && t[idx] == ")")
				{
					++idx;
				}
				::std::uint64_t dummy{};
				return sym_fn(sym_nm, dummy) ? 1ULL : 0ULL;
			}
			if (cur == "CONSTANT" && idx < count && t[idx] == "(")
			{
				++idx;
				::std::string_view kw{};
				if (idx < count && t[idx] != ")")
				{
					kw = t[idx++];
				}
				if (idx < count && t[idx] == ")")
				{
					++idx;
				}
				return (kw == "MAXPAGESIZE") ? 0x1000ULL : 0x1000ULL;
			}
			::std::uint64_t lit{};
			if (script_detail::parse_uint_literal(cur, lit))
			{
				return lit;
			}
			::std::uint64_t sym_val{};
			if (sym_fn(cur, sym_val))
			{
				return sym_val;
			}
			return 0u;
		}
	};

	parser_ctx ctx{toks, n, 0u, dot_addr, sym_lookup, sec_lookup};
	return ctx.parse_expr();
}

} // namespace fast_ld::elf

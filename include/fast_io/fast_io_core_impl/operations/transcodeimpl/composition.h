#pragma once

namespace fast_io
{
template <typename Owner>
class basic_transcode_endpoint;
/** @brief One public endpoint and its adjacent directional engine. Projection consumes the fresh-stage proof.
 * The projected owner must preserve the public stream reference, lifetime and terminal policy. An endpoint
 * that permits another borrow during transfer supplies an observation flag and sets it on every new borrow.
 */
template <typename Owner, typename Engine>
struct transcode_stage_projection
{
	using owner_type = Owner;
	using engine_type = Engine;
	Owner &endpoint;
	Engine &engine;
	bool fresh;
	bool const *observed{};
};

/** @brief A recipe must return to ordinary processing before any call made after another endpoint borrow. */
struct transcode_stage_witness
{
	bool const *input_observed{};
	bool const *output_observed{};
	transcode_stage_witness const *parent{};
	constexpr bool exclusive() const noexcept
	{
		for (auto cursor{this}; cursor; cursor = cursor->parent)
		{
			if ((cursor->input_observed && *cursor->input_observed) ||
				(cursor->output_observed && *cursor->output_observed))
			{
				return false;
			}
		}
		return true;
	}
};

/** @brief A provider's type function describes a pair in input-to-output order.
 * Its object CPO supplies a scoped implementation with the same per-call consumed and produced prefixes,
 * error order, nonterminal flush, terminal finish and logical input metric on the certified image language.
 * An absent recipe keeps both stages. The planner keeps the witness alive until the returned scope is destroyed.
 */
template <typename First, typename Second>
using transcode_stage_composition_t = typename decltype(transcode_stage_composition_define(
	transcode_reserve<First>, transcode_reserve<Second>))::type;

template <typename First, typename Second>
concept composable_transcode_stages = requires(First &first, Second &second, transcode_stage_witness witness) {
	{ transcode_stage_composition_define(transcode_reserve<First>, transcode_reserve<Second>) } noexcept
		-> ::std::same_as<io_type_t<transcode_stage_composition_t<First, Second>>>;
	{ transcode_stage_compose_define(io_type<transcode_stage_composition_t<First, Second>>, first, second, witness) } noexcept;
	requires ::std::is_class_v<decltype(transcode_stage_compose_define(
		io_type<transcode_stage_composition_t<First, Second>>, first, second, witness))>;
	requires ::std::is_nothrow_destructible_v<decltype(transcode_stage_compose_define(
		io_type<transcode_stage_composition_t<First, Second>>, first, second, witness))>;
};

namespace details
{
struct transcode_parallel_access;
template <typename T>
inline constexpr bool is_private_transcode_endpoint = false;
template <typename O>
inline constexpr bool is_private_transcode_endpoint<basic_transcode_endpoint<O>> = true;
template <typename T>
inline constexpr bool stock_transcode_owner = false;
template <typename... P>
inline constexpr bool stock_transcode_owner<basic_itranscoder<P...>> = true;
template <typename... P>
inline constexpr bool stock_transcode_owner<basic_otranscoder<P...>> = true;
template <typename... P>
inline constexpr bool stock_transcode_owner<basic_iotranscoder<P...>> = true;
template <typename T>
inline constexpr bool is_transcode_projection = false;
template <typename Owner, typename Engine>
inline constexpr bool is_transcode_projection<transcode_stage_projection<Owner, Engine>> = true;

/** @brief An opt-in transparent owner lends its actual, independently unaliased member for stage planning.
 * All actual reads, writes and layer visits still pass through the original wrapper.
 */
template <typename T>
constexpr decltype(auto) private_transcode_operand(T &value) noexcept
{
	if constexpr (requires {
					  { transcode_stage_owned_operand_define(value) } noexcept;
					  requires ::std::is_lvalue_reference_v<decltype(transcode_stage_owned_operand_define(value))>;
					  requires(!::std::same_as<::std::remove_cv_t<T>, ::std::remove_cvref_t<decltype(transcode_stage_owned_operand_define(value))>>);
				  })
	{
		return private_transcode_operand(transcode_stage_owned_operand_define(value));
	}
	else
	{
		return (value);
	}
}

template <bool Input, typename H>
using projected_transcode_stage = decltype(transcode_stage_projection_define(::std::bool_constant<Input>{}, ::std::declval<H &&>()));
template <bool Input, typename H>
concept projectable_transcode_stage = !::std::is_lvalue_reference_v<H> && requires(H &&handle) {
	{ transcode_stage_projection_define(::std::bool_constant<Input>{}, ::std::forward<H>(handle)) } noexcept;
	requires is_transcode_projection<projected_transcode_stage<Input, H>>;
};

// Preserve the existing direction-specific aliases for callers inspecting adapter policy.
template <typename Owner, typename = void>
struct transcode_endpoint_traits
{};
template <typename Owner>
struct transcode_endpoint_traits<Owner, ::std::void_t<typename Owner::traits_type>>
{
	using traits_type = typename Owner::traits_type;
};
template <typename Owner, typename = void>
struct transcode_endpoint_input
{};
template <typename Owner>
struct transcode_endpoint_input<Owner, ::std::void_t<typename Owner::input_char_type>>
{
	using input_char_type = typename Owner::input_char_type;
};
template <typename Owner, typename = void>
struct transcode_endpoint_output
{};
template <typename Owner>
struct transcode_endpoint_output<Owner, ::std::void_t<typename Owner::output_char_type>>
{
	using output_char_type = typename Owner::output_char_type;
};
template <typename Owner, typename = void>
struct transcode_endpoint_duplex
{};
template <typename Owner>
struct transcode_endpoint_duplex<Owner, ::std::void_t<typename Owner::input_traits_type>>
{
	using input_traits_type = typename Owner::input_traits_type;
	using output_traits_type = typename Owner::output_traits_type;
};
} // namespace details

/** @brief Keeps a stage private until ordinary observation or a scoped EOF transfer claims it. */
template <typename Owner>
class basic_transcode_endpoint : public details::transcode_endpoint_traits<Owner>, public details::transcode_endpoint_input<Owner>, public details::transcode_endpoint_output<Owner>, public details::transcode_endpoint_duplex<Owner>
{
	static_assert(details::stock_transcode_owner<Owner>);
	Owner owner;
	bool claimed{};
	bool observed{};
	bool privately_owned{};
	template <typename>
	friend class basic_transcode_endpoint;
	friend struct ::fast_io::details::transcode_parallel_access;

	template <bool Input>
	constexpr auto &stage() noexcept
	{
		if constexpr (requires { owner.transcode_engine; })
		{
			return owner.transcode_engine;
		}
		else if constexpr (Input)
		{
			return owner.input.transcode_engine;
		}
		else
		{
			return owner.output.transcode_engine;
		}
	}
	constexpr void observe() noexcept
	{
		if (!privately_owned)
		{
			claimed = observed = true;
		}
	}
	template <typename Direction>
	static constexpr bool fresh_direction(Direction const &d) noexcept
	{
		if (d.public_buffer.buffer_begin || d.transform_buffer.buffer_begin)
		{
			return false;
		}
		if constexpr (requires { d.source_buffer; })
		{
			if (d.state != itranscoder_state::open || d.source_buffer.buffer_begin || d.source_eof ||
				d.engine_finished || d.target_remainder.size || d.byte_boundary_offset)
			{
				return false;
			}
		}
		else
		{
			if (d.state != otranscoder_state::open || d.source_remainder.size)
			{
				return false;
			}
			if constexpr (requires { d.wire_remainder.size; })
			{
				if (d.wire_remainder.size)
				{
					return false;
				}
			}
		}
		if constexpr (requires { { transcode_stage_fresh_define(d.transcode_engine) } noexcept -> ::std::same_as<bool>; })
		{
			return transcode_stage_fresh_define(d.transcode_engine);
		}
		else
		{
			return true;
		}
	}
	static constexpr bool fresh_owner(Owner const &o) noexcept
	{
		if constexpr (requires { typename Owner::input_adapter_type; })
		{
			return fresh_direction(o.input) && fresh_direction(o.output);
		}
		else
		{
			return fresh_direction(o);
		}
	}
	static constexpr auto &output_side(Owner &o) noexcept
	{
		if constexpr (requires { typename Owner::output_adapter_type; })
		{
			return o.output;
		}
		else
		{
			return o;
		}
	}
	static constexpr bool finishable = requires(Owner &o) { output_side(o).finish(); };
#if defined(__HERBCEPTIONS__)
	static constexpr bool checked_finish = [] {
		if constexpr (finishable)
		{
			return throws((output_side(::std::declval<Owner &>()).finish()));
		}
		else
		{
			return false;
		}
	}();
#endif
	constexpr void mark_owned_child() noexcept
	{
		if constexpr (details::stock_transcode_owner<Owner> && requires { typename Owner::handle_storage_type::handle_type; })
		{
			using child = typename Owner::handle_storage_type::handle_type;
			if constexpr (::std::same_as<typename Owner::handle_storage_type, details::owned_otranscoder_handle<child>>)
			{
				auto &member{details::private_transcode_operand(owner.handle.get())};
				if constexpr (details::is_private_transcode_endpoint<::std::remove_reference_t<decltype(member)>>)
				{
					member.privately_owned = true;
				}
			}
		}
	}

public:
	using decorated_stream_type = typename Owner::decorated_stream_type;
	explicit basic_transcode_endpoint(Owner &&value) : owner(::std::move(value)), claimed(!fresh_owner(owner)),
													   observed(claimed)
	{
		mark_owned_child();
	}
	basic_transcode_endpoint(basic_transcode_endpoint const &) = delete;
	basic_transcode_endpoint(basic_transcode_endpoint &&other) noexcept(::std::is_nothrow_move_constructible_v<Owner>)
		: owner(::std::move(other.owner)), claimed(other.claimed), observed(other.claimed)
	{
		other.claimed = other.observed = true;
		mark_owned_child();
	}

	/** @brief Terminally commits the output direction of a named owner using that direction's error ABI. */
	void finish()
		requires(finishable
#if defined(__HERBCEPTIONS__)
				 && !checked_finish
#endif
		)
	{
		observe();
		output_side(owner).finish();
	}
#if defined(__HERBCEPTIONS__)
	void finish() throws
		requires(finishable && checked_finish)
	{
		observe();
		output_side(owner).finish();
	}
#endif

	friend constexpr decltype(auto) input_stream_ref_define(basic_transcode_endpoint &value) noexcept
		requires requires(Owner &o) { operations::input_stream_ref(o); }
	{
		value.observe();
		return operations::input_stream_ref(value.owner);
	}
	friend constexpr decltype(auto) output_stream_ref_define(basic_transcode_endpoint &value) noexcept
		requires requires(Owner &o) { operations::output_stream_ref(o); }
	{
		value.observe();
		return operations::output_stream_ref(value.owner);
	}
	friend constexpr decltype(auto) io_stream_ref_define(basic_transcode_endpoint &value) noexcept
		requires requires(Owner &o) { operations::io_stream_ref(o); }
	{
		value.observe();
		return operations::io_stream_ref(value.owner);
	}

	template <bool Input>
	friend constexpr auto transcode_stage_projection_define(::std::bool_constant<Input>, basic_transcode_endpoint &&value) noexcept
		requires((Input && requires(Owner &o) { operations::input_stream_ref(o); }) ||
				 (!Input && requires(Owner &o) { operations::output_stream_ref(o); }))
	{
		if (value.claimed)
		{
			value.observed = true;
		}
		value.claimed = true;
		auto &engine{value.template stage<Input>()};
		return transcode_stage_projection<Owner, ::std::remove_reference_t<decltype(engine)>>{
			value.owner, engine, !value.observed, __builtin_addressof(value.observed)};
	}
};

template <typename Owner>
inline constexpr bool temporary_output_finish_enabled<basic_transcode_endpoint<Owner>> = temporary_output_finish_enabled<Owner>;

/** @brief Stock storage exposes only an owned adjacent child for composition. A borrowed layer is an observer boundary. */
template <bool Input, typename Owner>
	requires details::stock_transcode_owner<Owner> && requires(Owner &owner) {
		typename Owner::handle_storage_type::handle_type;
		requires ::std::same_as<typename Owner::handle_storage_type,
								details::owned_otranscoder_handle<typename Owner::handle_storage_type::handle_type>>;
		requires details::projectable_transcode_stage<Input,
													  decltype(::std::move(details::private_transcode_operand(owner.handle.get())))>;
	}
inline constexpr decltype(auto) transcode_stage_child_define(::std::bool_constant<Input>, Owner &owner) noexcept
{
	return ::std::move(details::private_transcode_operand(owner.handle.get()));
}
} // namespace fast_io

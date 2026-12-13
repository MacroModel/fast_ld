#pragma once

namespace fast_io::details
{
template <typename First, typename Second>
concept observable_transcode_recipe = composable_transcode_stages<First, Second> && requires {
	{ transcode_stage_step_equivalent_define(io_type<transcode_stage_composition_t<First, Second>>) } noexcept
		-> ::std::same_as<::std::true_type>;
};

template <typename First,typename Second,bool Observable>
concept eligible_transcode_recipe = composable_transcode_stages<First,Second> &&
	(!Observable || observable_transcode_recipe<First,Second>);

/** @brief Keeps an admitted recipe in place until completion, unwind, or destruction of a suspended operation. */
template <typename A,typename B,bool Observable,bool = eligible_transcode_recipe<A,B,Observable>>
struct transcode_recipe
{
	template <typename... Args> constexpr explicit transcode_recipe(Args &&...) noexcept {}
};
template <typename A,typename B,bool Observable>
struct transcode_recipe<A,B,Observable,true>
{
	using tag = io_type_t<transcode_stage_composition_t<A,B>>;
	using scope = ::std::remove_cv_t<decltype(transcode_stage_compose_define(tag{},::std::declval<A &>(),
		::std::declval<B &>(),::std::declval<transcode_stage_witness &>()))>;
	union { char empty; scope active; };
	bool engaged{};
	transcode_recipe(transcode_recipe const &) = delete;
	transcode_recipe(A &a,B &b,transcode_stage_witness &witness,bool fresh) noexcept : empty{},engaged(fresh)
	{
		if (engaged)
			::new (static_cast<void *>(__builtin_addressof(active))) scope(transcode_stage_compose_define(tag{},a,b,witness));
	}
	~transcode_recipe() { if (engaged) active.~scope(); }
};

struct no_transcode_stage {};
template <bool Input,typename H,bool Observable,bool = projectable_transcode_stage<Input,H>>
struct transcode_stage_chain;

/** @brief A projected child borrows an existing subobject of the parent throughout the transfer. */
template <bool Input,typename Projection>
concept projectable_owned_transcode_child = requires(Projection &p) {
	{ transcode_stage_child_define(::std::bool_constant<Input>{},p.endpoint) } noexcept;
	requires ::std::is_rvalue_reference_v<decltype(transcode_stage_child_define(::std::bool_constant<Input>{},p.endpoint))>;
	requires projectable_transcode_stage<Input,decltype(transcode_stage_child_define(::std::bool_constant<Input>{},p.endpoint))>;
};

template <bool Input,typename Projection,bool Observable,bool = projectable_owned_transcode_child<Input,Projection>>
struct transcode_child_chain
{
	constexpr transcode_child_chain(Projection &,transcode_stage_witness const *,bool) noexcept {}
};

template <bool Input,typename H,bool Observable>
struct transcode_stage_chain<Input,H,Observable,false>
{
	using engine_type = no_transcode_stage;
	static constexpr bool projected = false;
	H &&raw;
	constexpr explicit transcode_stage_chain(H &&value,transcode_stage_witness const * = nullptr,bool = true) noexcept : raw(::std::forward<H>(value)) {}
	constexpr H &&endpoint() const noexcept { return ::std::forward<H>(raw); }
};

template <bool Input,typename H,bool Observable>
struct transcode_stage_chain<Input,H,Observable,true>
{
	using projection = projected_transcode_stage<Input,H>;
	using engine_type = typename projection::engine_type;
	static constexpr bool projected = true;
	projection stage;
	transcode_stage_witness witness;
	transcode_child_chain<Input,projection,Observable> nested;
	explicit transcode_stage_chain(H &&value,transcode_stage_witness const *ancestor = nullptr,bool fresh = true) noexcept
		: stage(transcode_stage_projection_define(::std::bool_constant<Input>{},::std::forward<H>(value))),
		  witness{stage.observed,nullptr,ancestor},nested(stage,__builtin_addressof(witness),fresh && stage.fresh) {}
	constexpr typename projection::owner_type &&endpoint() const noexcept { return ::std::move(stage.endpoint); }
};

template <bool Input,typename Projection,bool Observable>
struct transcode_child_chain<Input,Projection,Observable,true>
{
	using child_type = decltype(transcode_stage_child_define(::std::bool_constant<Input>{},::std::declval<Projection &>().endpoint));
	using child_chain = transcode_stage_chain<Input,child_type,Observable>;
	using parent_engine = typename Projection::engine_type;
	using child_engine = typename child_chain::engine_type;
	child_chain child;
	using recipe = ::std::conditional_t<Input,transcode_recipe<child_engine,parent_engine,Observable>,transcode_recipe<parent_engine,child_engine,Observable>>;
	recipe adjacent;

	static constexpr auto &first(Projection &p,child_chain &c) noexcept
	{ if constexpr (Input) return c.stage.engine; else return p.engine; }
	static constexpr auto &second(Projection &p,child_chain &c) noexcept
	{ if constexpr (Input) return p.engine; else return c.stage.engine; }
	transcode_child_chain(Projection &p,transcode_stage_witness const *ancestor,bool fresh) noexcept
		: child(transcode_stage_child_define(::std::bool_constant<Input>{},p.endpoint),ancestor,fresh),
		  adjacent(first(p,child),second(p,child),child.witness,fresh && child.stage.fresh) {}
};

template <typename Left,typename Right,bool Observable,bool = Left::projected && Right::projected &&
	eligible_transcode_recipe<typename Left::engine_type,typename Right::engine_type,Observable>>
struct transcode_across
{
	constexpr transcode_across(Left &,Right &) noexcept {}
};
template <typename Left,typename Right,bool Observable>
struct transcode_across<Left,Right,Observable,true>
{
	transcode_stage_witness witness;
	transcode_recipe<typename Left::engine_type,typename Right::engine_type,Observable> recipe;
	transcode_across(Left &in,Right &out) noexcept : witness{in.stage.observed,out.stage.observed},
		recipe(in.stage.engine,out.stage.engine,witness,in.stage.fresh && out.stage.fresh) {}
};

/** @brief Builds both directional chains and their middle edge in data-flow order. A missing recipe preserves
 * the original two stages and a missing child projection ends that chain. The existing adapters own all I/O.
 */
template <typename I,typename O,bool Observable,bool Plan>
struct transcode_transfer_plan
{
	transcode_stage_chain<true,I,Observable,Plan && projectable_transcode_stage<true,I>> input;
	transcode_stage_chain<false,O,Observable,Plan && projectable_transcode_stage<false,O>> output;
	transcode_across<decltype(input),decltype(output),Observable> across;
	constexpr transcode_transfer_plan(I &&in,O &&out) noexcept
		: input(::std::forward<I>(in)),output(::std::forward<O>(out)),across(input,output) {}
	transcode_transfer_plan(transcode_transfer_plan const &) = delete;
};
}

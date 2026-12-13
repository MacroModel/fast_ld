#pragma once

namespace fast_io::transcoders
{
/** @brief On the image of an identical mixed normalizer the second stage copies complete tokens.
 * Only a token cut by this particular input or output window can change a cursor or acquire a residual.
 * The ordinary engine remains available when the source language is unknown or another observer intervenes.
 */
template <::std::integral Char, eol_scheme To>
class basic_eol_output_stage
{
	using engine = basic_eol<Char, eol_scheme::mixed, To>;
	static constexpr Char cr{char_literal_v<u8'\r', Char>};
	static constexpr Char lf{char_literal_v<u8'\n', Char>};
	engine ordinary{};
	transcode_stage_witness const *witness{};
	bool after_cr{};
	bool pending_lf{};
	bool used{};

	constexpr void restore() noexcept
	{
		if (!witness)
		{
			return;
		}
		witness = nullptr;
		// The ordinary machine was fresh when the recipe started. Recreate its exact residual through
		// its public step: a terminal CR sets input suppression, a one-slot destination splits CRLF.
		if (after_cr || pending_lf)
		{
			Char pair[]{cr, lf}, scratch[2]{};
			ordinary.process(pair, pair + (after_cr ? 1 : 2), scratch, scratch + (pending_lf ? 1 : 2));
			after_cr = pending_lf = false;
		}
	}

	constexpr basic_transcode_process_result<Char, Char> process_image(Char const *first, Char const *last,
																	   Char *out, Char *out_last) noexcept
	{
		if (pending_lf && out != out_last)
		{
			*out++ = lf;
			pending_lf = false;
		}
		if (after_cr && first != last && out != out_last)
		{
			if (*first == lf)
			{
				++first;
			}
			after_cr = false;
		}
		if (first != last && out != out_last)
		{
			auto const available{static_cast<::std::size_t>(last - first)};
			auto const capacity{static_cast<::std::size_t>(out_last - out)};
			auto const count{available < capacity ? available : capacity};
			out = ::fast_io::details::non_overlapped_copy_n(first, count, out);
			first += count;
			if constexpr (To != eol_scheme::lf)
			{
				if (first[-1] == cr)
				{
					after_cr = first == last;
					if constexpr (To == eol_scheme::crlf)
					{
						// Every CR inside a canonical block has a following LF. The ordinary machine
						// accepts that LF with its CR, even if the output window splits their pair.
						if (first != last)
						{
							++first;
						}
						if (out == out_last)
						{
							pending_lf = true;
						}
						else
						{
							*out++ = lf;
						}
					}
				}
			}
		}
		return {first, out, first == last ? transcode_step_status::need_input : transcode_step_status::need_output};
	}

public:
	/** @brief Retains the underlying engine's stream equivalence across public buffer sizes. */
	friend constexpr ::std::true_type transcode_input_batch_define(transcode_reserve_t<basic_eol_output_stage>) noexcept
	{
		return {};
	}
	using from_value_type = Char;
	using to_value_type = Char;
	constexpr basic_eol_output_stage() noexcept = default;
	constexpr basic_eol_output_stage(basic_eol_output_stage const &) = delete;
	constexpr basic_eol_output_stage(basic_eol_output_stage &&other) noexcept
	{
		other.restore();
		ordinary = other.ordinary;
		used = other.used;
	}
	friend constexpr bool transcode_stage_fresh_define(basic_eol_output_stage const &stage) noexcept
	{
		return !stage.used;
	}

	struct image_scope
	{
		basic_eol_output_stage &stage;
		transcode_stage_witness witness;
		constexpr image_scope(basic_eol_output_stage &value, transcode_stage_witness proof) noexcept : stage(value), witness(proof)
		{
			stage.witness = __builtin_addressof(witness);
		}
		image_scope(image_scope const &) = delete;
		constexpr ~image_scope()
		{
			stage.restore();
		}
	};

	friend constexpr auto transcode_process_define(basic_eol_output_stage &stage, Char const *first,
												   Char const *last, Char *out, Char *end) noexcept
	{
		stage.used = true;
		if (stage.witness)
		{
			if (stage.witness->exclusive())
			{
				return stage.process_image(first, last, out, end);
			}
			stage.restore();
		}
		return stage.ordinary.process(first, last, out, end);
	}
	friend constexpr auto transcode_sync_flush_define(basic_eol_output_stage &stage, Char *out, Char *end) noexcept
	{
		stage.used = true;
		if (!stage.witness || !stage.witness->exclusive())
		{
			stage.restore();
			return stage.ordinary.sync_flush(out, end);
		}
		if (stage.pending_lf)
		{
			if (out == end)
			{
				return basic_transcode_drain_result<Char>{out, transcode_drain_status::need_output};
			}
			*out++ = lf;
			stage.pending_lf = false;
		}
		return basic_transcode_drain_result<Char>{out, transcode_drain_status::complete};
	}
	friend constexpr auto transcode_finish_define(basic_eol_output_stage &stage, Char *out, Char *end) noexcept
	{
		stage.used = true;
		stage.restore();
		return stage.ordinary.finish(out, end);
	}
	friend constexpr ::std::size_t transcode_min_output_size_define(transcode_reserve_t<basic_eol_output_stage>, transcode_phase) noexcept
	{
		return 1;
	}
	friend constexpr ::std::true_type transcode_output_prefixes_define(transcode_reserve_t<basic_eol_output_stage>) noexcept
	{
		return {};
	}
	template <bool Input>
	friend constexpr ::std::true_type async_transcode_step_define(transcode_reserve_t<basic_eol_output_stage>, ::std::bool_constant<Input>) noexcept
	{
		return {};
	}
	friend constexpr ::std::size_t transcode_sync_boundary_define(
		basic_eol_output_stage const &, Char const *first, Char const *last, ::std::size_t approx_pos) noexcept
	{
		::std::size_t const total{static_cast<::std::size_t>(last - first)};
		if (approx_pos == 0u || approx_pos >= total)
		{
			return approx_pos < total ? approx_pos : total;
		}
		if (first[approx_pos - 1u] == cr && first[approx_pos] == lf)
		{
			return approx_pos + 1u;
		}
		return approx_pos;
	}
	friend constexpr ::std::size_t transcode_max_expansion_define(
		::fast_io::io_reserve_type_t<char, basic_eol_output_stage>, ::std::size_t units) noexcept
	{
		return units * 2u + 8u;
	}
	friend constexpr basic_eol_output_stage transcode_fresh_engine_define(basic_eol_output_stage const &) noexcept
	{
		return {};
	}
};

struct eol_image_copy
{};
inline constexpr ::std::true_type transcode_stage_step_equivalent_define(io_type_t<eol_image_copy>) noexcept
{
	return {};
}
template <::std::integral Char, eol_scheme To>
inline constexpr auto transcode_stage_composition_define(transcode_reserve_t<basic_eol_output_stage<Char, To>>,
														 transcode_reserve_t<basic_eol_output_stage<Char, To>>) noexcept
{
	return io_type<eol_image_copy>;
}
template <::std::integral Char, eol_scheme To>
inline constexpr auto transcode_stage_compose_define(io_type_t<eol_image_copy>, basic_eol_output_stage<Char, To> &,
													 basic_eol_output_stage<Char, To> &output, transcode_stage_witness witness) noexcept
{
	return typename basic_eol_output_stage<Char, To>::image_scope{output, witness};
}
} // namespace fast_io::transcoders

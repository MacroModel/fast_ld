#include <fast_ld/elf/elf_debug_strings.h>

#include <array>
#include <cstddef>

// Exercise the copy failure path without corrupting a file or racing a writer.
int main()
{
	using namespace fast_ld::elf::linker_impl;
	::std::array<::std::byte, 641> input{}, output{};
	for (::std::size_t n{}; n != input.size(); ++n)
	{
		input[n] = static_cast<::std::byte>(n);
	}
	debug_string_runs::run spans[]{
		{input.data(), 0, 129},
		{input.data() + 129, 129, 640},
		{input.data() + 640, 640, 641}};
	debug_string_runs plan{{spans, 3}};
	debug_string_verifier check{true};
	// Both ends inside the same record, exact edges and a partial tail.
	for (::std::size_t step : {1u, 64u, 128u, 129u, 256u, 512u, 641u})
	{
		output.fill(::std::byte{0xff});
		for (::std::size_t i{}; i < input.size(); i += step)
		{
			plan.write(output.data() + i, i, ::std::min(i + step, input.size()), check);
		}
		if (check.failed.load() || input != output)
		{
			return 1;
		}
	}
	for (::std::size_t i : {0u, 128u, 129u, 256u, 639u, 640u})
	{
		debug_string_verifier probe{true};
		output[i] ^= ::std::byte{0x08};
		probe.check(output.data(), input.data(), input.size());
		// A later good tile must never clear an earlier error.
		plan.write(output.data(), 0, input.size(), probe);
		if (!probe.failed.load() || input != output)
		{
			return 2;
		}
	}
}

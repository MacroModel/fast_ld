#include <cstring>
#include <string_view>

#if !defined(_WIN32)
#include <cstdlib>
#include <unistd.h>
#endif

#include <fast_io.h>
#include <fast_ld/fast_ld.h>

int main(int argc, char **argv)
{
	::std::string_view const argv0{(argc > 0 && argv[0] != nullptr)
									   ? ::std::string_view{argv[0], ::std::strlen(argv[0])}
									   : ::std::string_view{"fld"}};

#if !defined(_WIN32)
	// Support `fld -run <command> [args...]` (sets `FLD_PATH`, injects `LD_PRELOAD=fld-wrapper.so`,
	// and prepends `libexec/fld` to `PATH` so `gcc`, `clang`, `make`, `ninja`, `cmake`, and `cargo`
	// transparently link every target with `fast_ld`!):
	if (argc >= 3 && (::std::strcmp(argv[1], "-run") == 0 || ::std::strcmp(argv[1], "--run") == 0))
	{
		char self_buf[4096]{};
		ssize_t const n{::readlink("/proc/self/exe", self_buf, sizeof(self_buf) - 1u)};
		if (n > 0)
		{
			self_buf[n] = '\0';
			::setenv("FLD_PATH", self_buf, 1);

			::std::string_view const self_sv{self_buf, static_cast<::std::size_t>(n)};
			auto const [exe_dir, _]{::fast_ld::core::split_parent_and_filename(self_sv)};

			// Locate `fld-wrapper.so` either adjacent to `fld` or in `../lib/fld/fld-wrapper.so`:
			auto const cand1{::fast_io::concat_fast_io(exe_dir, "/fld-wrapper.so")};
			auto const cand2{::fast_io::concat_fast_io(exe_dir, "/../lib/fld/fld-wrapper.so")};
			::std::string_view wrapper_so{};
			if (::access(cand1.c_str(), R_OK) == 0)
			{
				wrapper_so = {cand1.data(), cand1.size()};
			}
			else if (::access(cand2.c_str(), R_OK) == 0)
			{
				wrapper_so = {cand2.data(), cand2.size()};
			}
			if (!wrapper_so.empty())
			{
				char const *old_preload{::getenv("LD_PRELOAD")};
				if (old_preload != nullptr && old_preload[0] != '\0')
				{
					auto const merged{::fast_io::concat_fast_io(
						wrapper_so, ":", ::fast_io::mnp::os_c_str(old_preload))};
					::setenv("LD_PRELOAD", merged.c_str(), 1);
				}
				else
				{
					auto const single{::fast_io::concat_fast_io(wrapper_so)};
					::setenv("LD_PRELOAD", single.c_str(), 1);
				}
			}

			// Also prepend `../libexec/fld` (if present) so `PATH`-based `ld` lookups resolve to `fast_ld`:
			auto const libexec_dir{::fast_io::concat_fast_io(exe_dir, "/../libexec/fld")};
			if (::access(libexec_dir.c_str(), X_OK) == 0)
			{
				char const *old_path{::getenv("PATH")};
				if (old_path != nullptr && old_path[0] != '\0')
				{
					auto const new_path{::fast_io::concat_fast_io(
						libexec_dir, ":", ::fast_io::mnp::os_c_str(old_path))};
					::setenv("PATH", new_path.c_str(), 1);
				}
			}
		}
		::execvp(argv[2], argv + 2);
		::fast_io::io::perrln("fast_ld -run: failed to exec ", ::fast_io::mnp::os_c_str(argv[2]));
		return 1;
	}
#endif

	{
		auto const [_, base_raw]{::fast_ld::core::split_parent_and_filename(argv0)};
		if (base_raw.find("lld") != ::std::string_view::npos ||
			base_raw.find("wasm-ld") != ::std::string_view::npos ||
			(argc >= 3 && (::std::strcmp(argv[1], "-flavor") == 0 || ::std::strcmp(argv[1], "--flavor") == 0)))
		{
			::fast_ld::driver_is_lld_persona() = true;
		}
	}

	::fast_ld::core::fld_vec<::std::string_view> args{};
	if (argc > 1)
	{
		args.reserve(static_cast<::std::size_t>(argc - 1));
		for (int i{1}; i < argc; ++i)
		{
			if (argv[i] != nullptr)
			{
				args.push_back(::std::string_view{argv[i], ::std::strlen(argv[i])});
			}
		}
	}

	::std::size_t prefix_skip{};
	::fast_ld::flavor const fl{
		::fast_ld::detect_driver_flavor(argv0, args.data(), args.size(), prefix_skip)};

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
#if defined(__has_feature)
#if !__has_feature(address_sanitizer) && !__has_feature(thread_sanitizer)
	::fast_ld::core::cli_fast_exit_enabled() = true;
#endif
#else
	::fast_ld::core::cli_fast_exit_enabled() = true;
#endif
#endif

	::fast_ld::link_diagnostic diag{};
	::fast_ld::errc const rc{
		::fast_ld::link(fl, args.data() + prefix_skip, args.size() - prefix_skip, diag)};
	if (rc != ::fast_ld::errc::ok)
	{
		if (!diag.message.empty())
		{
			::fast_io::io::perrln(diag.message);
		}
		else
		{
			::fast_io::io::perrln("fast_ld: link failed (", ::fast_ld::errc_name(rc), ")");
		}
		return 1;
	}
#if defined(__SANITIZE_ADDRESS__)
	return 0;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
	return 0;
#else
	::fast_io::fast_exit(0);
#endif
#else
	::fast_io::fast_exit(0);
#endif
}

#if !defined(_WIN32)
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <cstdarg>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <spawn.h>
#include <unistd.h>

extern char **environ;

namespace
{

[[nodiscard]] bool is_intercepted_linker_path(char const *path) noexcept
{
	if (path == nullptr)
	{
		return false;
	}
	char const *base{::std::strrchr(path, '/')};
	base = (base != nullptr) ? (base + 1) : path;
	if (::std::strcmp(base, "ld") == 0 ||
		::std::strcmp(base, "ld.bfd") == 0 ||
		::std::strcmp(base, "ld.gold") == 0 ||
		::std::strcmp(base, "ld.lld") == 0 ||
		::std::strcmp(base, "ld.fld") == 0 ||
		::std::strcmp(base, "ld64.lld") == 0 ||
		::std::strcmp(base, "ld64.fld") == 0 ||
		::std::strcmp(base, "real-ld") == 0 ||
		::std::strcmp(base, "collect-ld") == 0)
	{
		return true;
	}
	// Match `<triple>-ld`, `<triple>-ld.bfd`, `<triple>-ld.gold`, `<triple>-ld.lld`, `<triple>-ld.fld`:
	::std::size_t const len{::std::strlen(base)};
	auto ends_with = [&](char const *sfx) noexcept -> bool {
		::std::size_t const slen{::std::strlen(sfx)};
		return len > slen && ::std::memcmp(base + (len - slen), sfx, slen) == 0;
	};
	return ends_with("-ld") || ends_with("-ld.bfd") || ends_with("-ld.gold") ||
		   ends_with("-ld.lld") || ends_with("-ld.fld");
}

[[nodiscard]] char const *resolve_fld_target(char const *orig) noexcept
{
	if (!is_intercepted_linker_path(orig))
	{
		return orig;
	}
	char const *fld_path{::getenv("FLD_PATH")};
	return (fld_path != nullptr && fld_path[0] != '\0') ? fld_path : orig;
}

#if !defined(__APPLE__)
[[nodiscard]] int count_va_args(char const *first, va_list ap_in) noexcept
{
	int argc{};
	if (first != nullptr)
	{
		++argc;
		va_list ap;
		va_copy(ap, ap_in);
		while (va_arg(ap, char const *) != nullptr)
		{
			++argc;
		}
		va_end(ap);
	}
	return argc;
}
#endif

} // namespace

#if defined(__APPLE__)

namespace
{

struct dyld_interpose_tuple
{
	void const *replacement;
	void const *replacee;
};

int fld_interpose_execve(char const *pathname, char *const argv[], char *const envp[])
{
	return ::execve(resolve_fld_target(pathname), argv, envp);
}

int fld_interpose_execv(char const *pathname, char *const argv[])
{
	return ::execv(resolve_fld_target(pathname), argv);
}

int fld_interpose_execvp(char const *file, char *const argv[])
{
	return ::execvp(resolve_fld_target(file), argv);
}

int fld_interpose_posix_spawn(
	pid_t *pid,
	char const *path,
	posix_spawn_file_actions_t const *file_actions,
	posix_spawnattr_t const *attrp,
	char *const argv[],
	char *const envp[])
{
	return ::posix_spawn(pid, resolve_fld_target(path), file_actions, attrp, argv, envp);
}

int fld_interpose_posix_spawnp(
	pid_t *pid,
	char const *file,
	posix_spawn_file_actions_t const *file_actions,
	posix_spawnattr_t const *attrp,
	char *const argv[],
	char *const envp[])
{
	return ::posix_spawnp(pid, resolve_fld_target(file), file_actions, attrp, argv, envp);
}

[[gnu::used, gnu::section("__DATA,__interpose")]]
dyld_interpose_tuple const fld_dyld_interposers[]{
	{reinterpret_cast<void const *>(&fld_interpose_execve), reinterpret_cast<void const *>(&::execve)},
	{reinterpret_cast<void const *>(&fld_interpose_execv), reinterpret_cast<void const *>(&::execv)},
	{reinterpret_cast<void const *>(&fld_interpose_execvp), reinterpret_cast<void const *>(&::execvp)},
	{reinterpret_cast<void const *>(&fld_interpose_posix_spawn), reinterpret_cast<void const *>(&::posix_spawn)},
	{reinterpret_cast<void const *>(&fld_interpose_posix_spawnp), reinterpret_cast<void const *>(&::posix_spawnp)},
};

} // namespace

#else

extern "C"
{

	[[gnu::visibility("default")]] int execve(char const *pathname, char *const argv[], char *const envp[])
	{
		using fn_t = int (*)(char const *, char *const[], char *const[]);
		static auto const real_fn{reinterpret_cast<fn_t>(::dlsym(RTLD_NEXT, "execve"))};
		return real_fn(resolve_fld_target(pathname), argv, envp);
	}

	[[gnu::visibility("default")]] int execv(char const *pathname, char *const argv[])
	{
		return ::execve(resolve_fld_target(pathname), argv, environ);
	}

	[[gnu::visibility("default")]] int execvp(char const *file, char *const argv[])
	{
		using fn_t = int (*)(char const *, char *const[]);
		static auto const real_fn{reinterpret_cast<fn_t>(::dlsym(RTLD_NEXT, "execvp"))};
		return real_fn(resolve_fld_target(file), argv);
	}

	[[gnu::visibility("default")]] int execvpe(char const *file, char *const argv[], char *const envp[])
	{
		using fn_t = int (*)(char const *, char *const[], char *const[]);
		static auto const real_fn{reinterpret_cast<fn_t>(::dlsym(RTLD_NEXT, "execvpe"))};
		return real_fn(resolve_fld_target(file), argv, envp);
	}

	[[gnu::visibility("default")]] int execl(char const *pathname, char const *arg, ...)
	{
		va_list ap;
		va_start(ap, arg);
		int const n{count_va_args(arg, ap)};
		char **argv{static_cast<char **>(__builtin_alloca(static_cast<::std::size_t>(n + 1) * sizeof(char *)))};
		if (n > 0)
		{
			argv[0] = const_cast<char *>(arg);
			for (int i{1}; i < n; ++i)
			{
				argv[i] = const_cast<char *>(va_arg(ap, char const *));
			}
		}
		argv[n] = nullptr;
		va_end(ap);
		return ::execve(resolve_fld_target(pathname), argv, environ);
	}

	[[gnu::visibility("default")]] int execlp(char const *file, char const *arg, ...)
	{
		va_list ap;
		va_start(ap, arg);
		int const n{count_va_args(arg, ap)};
		char **argv{static_cast<char **>(__builtin_alloca(static_cast<::std::size_t>(n + 1) * sizeof(char *)))};
		if (n > 0)
		{
			argv[0] = const_cast<char *>(arg);
			for (int i{1}; i < n; ++i)
			{
				argv[i] = const_cast<char *>(va_arg(ap, char const *));
			}
		}
		argv[n] = nullptr;
		va_end(ap);
		return ::execvp(resolve_fld_target(file), argv);
	}

	[[gnu::visibility("default")]] int posix_spawn(
		pid_t *pid,
		char const *path,
		posix_spawn_file_actions_t const *file_actions,
		posix_spawnattr_t const *attrp,
		char *const argv[],
		char *const envp[])
	{
		using fn_t = int (*)(pid_t *, char const *, posix_spawn_file_actions_t const *, posix_spawnattr_t const *, char *const[], char *const[]);
		static auto const real_fn{reinterpret_cast<fn_t>(::dlsym(RTLD_NEXT, "posix_spawn"))};
		return real_fn(pid, resolve_fld_target(path), file_actions, attrp, argv, envp);
	}

	[[gnu::visibility("default")]] int posix_spawnp(
		pid_t *pid,
		char const *file,
		posix_spawn_file_actions_t const *file_actions,
		posix_spawnattr_t const *attrp,
		char *const argv[],
		char *const envp[])
	{
		using fn_t = int (*)(pid_t *, char const *, posix_spawn_file_actions_t const *, posix_spawnattr_t const *, char *const[], char *const[]);
		static auto const real_fn{reinterpret_cast<fn_t>(::dlsym(RTLD_NEXT, "posix_spawnp"))};
		return real_fn(pid, resolve_fld_target(file), file_actions, attrp, argv, envp);
	}

} // extern "C"

#endif
#endif

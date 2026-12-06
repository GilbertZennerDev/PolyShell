#include "NativeCommands.h"

#include <unordered_set>

namespace {

// Rule for adding a name: it must be a standalone program (not a shell
// builtin or alias) with the same flags on every OS. Names that clash with a
// PowerShell alias or a different Windows tool (wget, convert, sort, find ...)
// do NOT belong here.
const std::vector<const char*>& names() {
    static const std::vector<const char*> list = {
        // version control, forges
        "git", "gh", "glab", "svn", "hg",
        // containers, clusters, infrastructure
        "docker", "docker-compose", "podman", "kubectl", "helm", "minikube", "kind", "terraform",
        "tofu", "ansible", "ansible-playbook", "vagrant", "packer",
        // JavaScript / TypeScript
        "node", "npm", "npx", "pnpm", "yarn", "bun", "bunx", "deno", "tsc", "ts-node", "tsx", "eslint",
        "prettier", "vite", "next", "nuxt", "ng", "vue", "svelte-kit", "astro", "turbo", "nx", "jest",
        "vitest", "playwright", "cypress",
        // Python
        "python", "python3", "pip", "pip3", "pipx", "uv", "poetry", "conda", "pytest", "black", "ruff",
        "jupyter",
        // other languages and build tools
        "ruby", "gem", "bundle", "rails", "go", "cargo", "rustc", "rustup", "java", "javac", "jar",
        "mvn", "gradle", "dotnet", "php", "composer", "perl", "lua", "dart", "flutter", "swift", "kotlin",
        "scala", "sbt", "elixir", "mix", "cmake", "ninja", "make", "gcc", "g++", "clang", "clang++",
        "meson", "bazel",
        // network and remote
        "curl", "ssh", "scp", "sftp", "ssh-keygen", "ssh-add", "rsync", "openssl", "nmap", "telnet",
        "hostname", "whoami",
        // cloud and hosting CLIs
        "aws", "az", "gcloud", "firebase", "vercel", "netlify", "wrangler", "flyctl", "fly", "heroku",
        "supabase", "railway", "doctl", "gsutil",
        // data and media
        "jq", "yq", "sqlite3", "psql", "mysql", "mongosh", "redis-cli", "ffmpeg", "ffprobe", "magick",
        "yt-dlp", "pandoc", "7z", "7za", "tar",
        // editors and AI tools
        "code", "vim", "nvim", "nano", "emacs", "claude", "ollama", "codex",
        // mobile
        "adb", "fastboot", "xcodebuild", "pod",
        // misc
        "tmux", "htop", "btop", "fzf", "rg", "fd", "bat", "delta", "hugo", "jekyll", "mkcert", "ngrok",
    };
    return list;
}

const std::unordered_set<std::string>& nameSet() {
    static const std::unordered_set<std::string> set(names().begin(), names().end());
    return set;
}

} // namespace

bool isCrossPlatformCommand(const std::string& name) { return nameSet().count(name) > 0; }

std::vector<std::string> crossPlatformCommands() {
    return std::vector<std::string>(names().begin(), names().end());
}

#pragma once
// The game's own functions and the calls between them, built from either of REA's two reports. Names come from the game
// and are untrusted. Code the compiler made (coroutines, async functions, lambdas, local functions) is credited to the
// function that caused it.
#include "code_rules.h"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ludoris::inspection::gamecode {

// Control and text-direction characters removed, cut at 160 characters.
std::string safeName(std::string_view raw);

struct ExternalCall {
    std::string target;    // full name, "UnityEngine.GameObject..ctor"
    std::string shown;     // as written in a path, "new GameObject"
};
ExternalCall externalCall(std::string_view fullName);

struct CodeNode {
    std::uint32_t file = 0;            // index into CodeGraph::files
    std::string type;                  // full name of the class the function belongs to
    std::string name;                  // function name
    std::string label;                 // "Class.Function", with a note for a coroutine or async body
    std::optional<std::uint32_t> rva;
    bool deferred = false;             // a coroutine or async body: runs in steps, never "every frame"
    bool takesGameTime = false;        // XNA, MonoGame and FNA's per-frame signature
    std::vector<std::uint32_t> calls;  // other functions of the game
    std::vector<ExternalCall> externals;
};

struct CodeGraph {
    std::vector<std::string> files;       // assembly names, or GameAssembly.dll
    std::vector<CodeNode> nodes;
    std::vector<std::string> classNames;  // simple names of the game's classes, compiler-made ones left out
    std::uint64_t calls = 0;              // call sites seen in the game's code
    std::uint64_t ambiguousCalls = 0;     // IL2CPP: the target address carries several names, so no name was taken
};

// Feed the "types", "call_edges" and (for .NET games) "methods" entries of one assembly at a time.
class ManagedGraphBuilder {
public:
    void beginFile(std::string assembly);
    void add(std::string_view section, const nlohmann::json& entry);
    void endFile();
    void discardFile();   // the report failed: forget what it sent
    CodeGraph finish();

private:
    struct Type {
        std::string printed, name, composed;
        std::uint32_t enclosing = 0, firstMethod = 0, methodCount = 0;
    };
    struct Call {
        std::uint32_t caller = 0, target = 0;   // method rows; target only for a method of the same assembly
        std::string callerName, targetType, targetName;
    };
    struct File {
        std::string name;
        std::unordered_map<std::uint32_t, Type> types;   // by type row
        std::vector<Call> calls;
        std::vector<std::uint32_t> gameTime;             // method rows that take a GameTime
    };
    struct Pending {   // a call to a game class by name, joined once every assembly is read
        std::uint32_t from = 0;
        std::string type, name;
    };

    void resolve(std::uint32_t fileIndex);

    File file_;
    CodeGraph graph_;
    std::unordered_map<std::string, std::vector<std::uint32_t>> byName_;   // "type\nfunction" -> nodes
    std::unordered_set<std::string> gameTypes_;
    std::vector<Pending> pending_;
};

struct Il2cppProgram {
    struct Image {
        std::string name;
        std::uint32_t typeStart = 0, typeCount = 0;
    };
    struct Type {
        std::string name, space;
        std::int64_t enclosing = -1;
    };
    struct Method {
        std::string name;
        std::uint32_t type = 0;
        std::optional<std::uint32_t> rva;
    };
    std::vector<Image> images;
    std::vector<Type> types;
    std::vector<Method> methods;
    std::size_t addresses = 0;   // entries of method_addresses received so far

    // The "images", "types", "methods" and "method_addresses" entries of an IL2CPP report.
    void add(std::string_view section, const nlohmann::json& entry);

    std::vector<bool> gameTypes() const;                        // not from .NET, Mono or Unity
    std::vector<std::uint32_t> gameFunctionStarts() const;      // addresses to look for calls in
    std::unordered_set<std::uint32_t> functionStarts() const;   // every known function address
};

using CallMap = std::unordered_map<std::uint32_t, std::vector<std::uint32_t>>;   // caller address -> called addresses

// `calls` may be empty (names only). An address shared by several functions is followed only when every name on it
// means the same to the rules.
CodeGraph buildIl2cppGraph(const Il2cppProgram& program, const CodeRules& rules, const CallMap& calls);

}  // namespace ludoris::inspection::gamecode

import pathlib
import tempfile
import unittest
from unittest import mock

from cpp_inventory import installed_headers, public_declarations
import kotlin_coverage


class KotlinCoverageTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.directory = pathlib.Path(temporary.name)

    def write(self, name, content):
        path = self.directory / name
        path.write_text(content, encoding="utf-8")
        return path

    def assert_report_fails(self, constant, value, message):
        with mock.patch.object(kotlin_coverage, constant, value):
            with self.assertRaisesRegex(RuntimeError, message):
                kotlin_coverage.report()

    def test_committed_report_is_current(self):
        kotlin_coverage.check_report(kotlin_coverage.report())

    def test_check_rejects_a_bound_member_missing_from_instrumented_tests(self):
        original = kotlin_coverage.ANDROID_DIRECTORY
        sources = list(original.glob("*/src/androidTest/**/*.kt"))
        for source in sources:
            target = self.directory / source.relative_to(original)
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(source.read_text(encoding="utf-8"), encoding="utf-8")

        cases = (
            ("LuxPlayerPlaybackTest.kt", "player.seeking", "false", "state.seeking",
             r"Player bindings missing from instrumented Kotlin tests: seeking \(LuxPlayer\.seeking\)"),
            ("LuxMediaBindingsTest.kt", "track.kind", "LuxTextTrackKind.Captions", "control.kind",
             r"TextTrack bindings missing from instrumented Kotlin tests: kind \(LuxTextTrack\.kind\)"),
        )
        with mock.patch.object(kotlin_coverage, "ANDROID_DIRECTORY", self.directory), mock.patch(
            "sys.argv", ["kotlin_coverage.py", "--check"]
        ):
            kotlin_coverage.main()
            for name, access, replacement, unrelated, message in cases:
                with self.subTest(access=access):
                    target = next(self.directory / path.relative_to(original) for path in sources if path.name == name)
                    content = target.read_text(encoding="utf-8")
                    self.assertIn(access, content)
                    self.assertTrue(any(unrelated in path.read_text(encoding="utf-8") for path in sources))
                    target.write_text(content.replace(access, replacement), encoding="utf-8")
                    try:
                        with self.assertRaisesRegex(RuntimeError, message):
                            kotlin_coverage.main()
                    finally:
                        target.write_text(content, encoding="utf-8")

    def test_instrumented_references_ignore_unit_tests_comments_and_strings(self):
        for path, source in (
            ("core/src/androidTest/kotlin/Example.kt", '''
                val player: LuxPlayer = LuxPlayer(context)
                player.volume = 0.5
                assertTrue(player.paused == false)
                player.fastSeek(4.0)
                // player.seekToLive()
                /* player.play() */
                /* /* nested Kotlin comment */ player.dateAtMillis(1.0) } */
                player.pause()
                val diagnostic = "player.targetLatency"
                val playlist = """player.dateAtMillis(1.0)"""
            '''),
            ("core/src/test/kotlin/Example.kt", "player.canPlayType(type)"),
        ):
            target = self.directory / path
            target.parent.mkdir(parents=True)
            target.write_text(source, encoding="utf-8")

        self.assertEqual(
            kotlin_coverage.instrumented_references(self.directory),
            {"LuxPlayer.<init>", "LuxPlayer.volume=", "LuxPlayer.paused", "LuxPlayer.fastSeek", "LuxPlayer.pause"},
        )

    def test_instrumented_references_respect_receiver_scope(self):
        code = """
            use { receiver: LuxPlayer ->
                receiver.play()
                val wrapper = Wrapper()
                wrapper.receiver.volume = 0.5
                useState { receiver: LuxState -> receiver.seeking }
                useState { receiver -> receiver.paused }
                fun inspect(receiver: LuxState): Boolean {
                    return receiver.ended
                }
                if (condition) {
                    val receiver = createUi()
                    receiver.duration
                }
                receiver.pause()
            }
            receiver.ended
        """
        self.assertEqual(
            set(kotlin_coverage.references_in_source(code)),
            {"LuxPlayer.play", "LuxState.seeking", "LuxState.ended", "LuxPlayer.pause"},
        )

    def test_an_unclassified_player_declaration_fails(self):
        header = kotlin_coverage.PLAYER_HEADER.read_text(encoding="utf-8").replace(
            "  void Pause();", "  void Pause();\n  void Rewind();")
        self.assert_report_fails("PLAYER_HEADER", self.write("player.h", header),
                                 "Unclassified Player.*Rewind")

    def test_a_stale_player_classification_fails(self):
        header = kotlin_coverage.PLAYER_HEADER.read_text(encoding="utf-8").replace("  void Pause();\n", "")
        self.assert_report_fails("PLAYER_HEADER", self.write("player.h", header), "Stale Player.*Pause")

    def test_a_member_missing_from_the_kotlin_baseline_fails(self):
        api = kotlin_coverage.KOTLIN_API.read_text(encoding="utf-8").replace(" fun setVolume ", " fun renamed ")
        self.assert_report_fails("KOTLIN_API", self.write("lux-core.api", api),
                                 r"Player bindings name missing Kotlin API: LuxPlayer\.volume=$")

    def test_an_event_without_a_kotlin_class_fails(self):
        api = kotlin_coverage.KOTLIN_API.read_text(encoding="utf-8").replace(
            "class cat/lux/LuxEndedEvent ", "class cat/lux/LuxFinishedEvent ")
        self.assert_report_fails("KOTLIN_API", self.write("lux-core.api", api),
                                 "Events without a Kotlin class: EndedEvent")

    def test_an_unclassified_public_type_fails(self):
        for header in kotlin_coverage.PLAYER_INCLUDE.glob("*.h"):
            self.write(header.name, header.read_text(encoding="utf-8"))
        self.write("chapters.h", "struct Chapter {\n  double start = 0.0;\n};\n")
        self.assert_report_fails("PLAYER_INCLUDE", self.directory, "Unclassified public type.*Chapter")

    def test_additions_to_installed_headers_require_classification(self):
        headers = list(installed_headers(kotlin_coverage.ROOT))
        for name, declaration, missing in (
            ("umbra/base/url_redactor.h", "int NewDiagnostic();",
             "umbra::base::NewDiagnostic"),
            ("umbra/base/url_redactor.h", "template<class T> struct CodecTraits; struct Future;",
             r"umbra::base::CodecTraits, umbra::base::Future"),
            ("umbra/base/url_redactor.h", "struc\\\nt Future* CreateFuture(); void Read(struct Extra*);",
             r"umbra::base::Extra, umbra::base::Future"),
            ("umbra/drm/drm.h", "class Monitor { public: void Update(); private: void Hidden(); };",
             "umbra::drm::Monitor::Update"),
            ("umbra/ads/ad_manager.h", "int ResolveOffset(double seconds);",
             "umbra::ads::ResolveOffset"),
        ):
            with self.subTest(header=name):
                original = dict(headers)[name]
                content = original.read_text(encoding="utf-8")
                namespace = "::".join(name.split("/")[:2])
                content = content.replace(f"namespace {namespace} {{", f"namespace {namespace} {{\n{declaration}", 1)
                revised = self.write(original.name, content)
                with mock.patch.object(kotlin_coverage, "installed_headers",
                                       return_value=[(key, revised if key == name else path)
                                                     for key, path in headers]):
                    with self.assertRaisesRegex(RuntimeError, rf"{name}: unclassified declarations: .*{missing}"):
                        kotlin_coverage.report()

    def test_new_cmake_install_root_requires_header_classification(self):
        source = self.directory / "umbra/modules/example"
        (source / "include/umbra/example").mkdir(parents=True)
        (source / "CMakeLists.txt").write_text(
            'install(\n  DIRECTORY "include/"\n  DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"\n)\n',
            encoding="utf-8",
        )
        (source / "include/umbra/example/example.hpp").write_text(
            "namespace umbra::example { int Read(); }", encoding="utf-8",
        )
        (source / "private.h").write_text("int Private();", encoding="utf-8")
        added = list(installed_headers(self.directory))
        self.assertEqual([name for name, _ in added], ["umbra/example/example.hpp"])
        with mock.patch.object(kotlin_coverage, "installed_headers",
                               return_value=[*installed_headers(kotlin_coverage.ROOT), *added]):
            with self.assertRaisesRegex(RuntimeError, r"Unclassified installed C\+\+ header.*example.hpp"):
                kotlin_coverage.report()

    def test_public_declarations_follow_owners_and_access(self):
        header = self.write("example.h", """
            namespace umbra::example {
            namespace internal { void Helper(); }
            namespace detail_api = umbra::hidden;
            typedef struct NativeRecord { int first, second; } NativeAlias;
            template <typename T>
            class Service {
             public:
              struct Options {
                std::function<void(T)> callback;
              };
              void Run(int count = 1'000) { Hidden(); }
              void Run(double count);
             private:
              void Hidden();
            };
            }
        """)
        self.assertEqual(public_declarations(header), {
            "umbra::example::detail_api": 1,
            "umbra::example::NativeAlias": 1,
            "umbra::example::NativeRecord": 1,
            "umbra::example::NativeRecord::first": 1,
            "umbra::example::NativeRecord::second": 1,
            "umbra::example::Service": 1,
            "umbra::example::Service::Options": 1,
            "umbra::example::Service::Options::callback": 1,
            "umbra::example::Service::Run": 2,
        })

    def test_public_declarations_see_inline_namespaces_and_elaborated_return_types(self):
        header = self.write("example.h", """
            namespace n { inline namespace v1 { int new_api(); } struct Opaque* open(); }
            namespace n::inline v2 {
              enum Mode : int;
              enum Mode mode();
              union Value* value();
            }
        """)
        self.assertEqual(public_declarations(header), {
            "n::v1::new_api": 1,
            "n::Opaque": 1,
            "n::open": 1,
            "n::v2::Mode": 1,
            "n::v2::Value": 1,
            "n::v2::mode": 1,
            "n::v2::value": 1,
        })

    def test_elaborated_types_share_the_entry_for_a_forward_declaration_or_definition(self):
        names = public_declarations(self.write("example.h", """
            namespace n {
              struct Future* CreateFuture();
              void Read(const struct Extra*, struct Future*);
              auto Other() -> union Result*;
              struct Future {};
            }
            namespace n { struct Extra; union Result; }
            namespace other { struct Extra* Read(); }
        """))
        self.assertEqual(names, {
            "n::CreateFuture": 1,
            "n::Extra": 1,
            "n::Future": 1,
            "n::Other": 1,
            "n::Read": 1,
            "n::Result": 1,
            "other::Extra": 1,
            "other::Read": 1,
        })

    def test_line_splicing_precedes_comment_removal_and_directive_recognition(self):
        splice = "\\\n"
        lines = [
            "/" + splice + "/ struct Ignored;",
            "// struct AlsoIgnored;" + splice + "struct StillIgnored;",
            "#de" + splice + "fine LIMIT 1",
            "#i" + splice + "f defined(LIMIT)",
            "struc" + splice + "t Fu" + splice + "ture* Create();",
            "#end" + splice + "if",
        ]
        header = self.write("example.h", "\n".join(lines) + "\n")
        self.assertEqual(public_declarations(header), {"LIMIT": 1, "Future": 1, "Create": 1})

    def test_public_declarations_keep_every_declarator(self):
        header = self.write("example.h", """
            struct Record {
              int narrow : 3, wide : 4;
              int left = limit < 2, right = 3;
              std::map<int, int> table = std::map<int, int>{};
              void Run(int count = 1, const char* label = "a=b");
            };
            typedef void (*Callback)(void* context);
        """)
        self.assertEqual(public_declarations(header), {
            "Record": 1,
            "Record::narrow": 1,
            "Record::wide": 1,
            "Record::left": 1,
            "Record::right": 1,
            "Record::table": 1,
            "Record::Run": 1,
            "Callback": 1,
        })

    def test_public_declarations_split_comparison_operators(self):
        names = public_declarations(self.write("example.h", """
            class Input {};
            bool operator<(Input, Input), operator>(Input, Input);
            struct S {
              bool operator<(const S&) const, operator<=(const S&) const, operator<<(int) const;
              S &operator=(const S&), *operator->();
            };
        """))
        self.assertEqual(dict(names), {
            "Input": 1,
            "operator<": 1,
            "operator>": 1,
            "S": 1,
            "S::operator<": 1,
            "S::operator<=": 1,
            "S::operator<<": 1,
            "S::operator=": 1,
            "S::operator->": 1,
        })

    def test_public_declarations_name_the_declarator_and_not_its_expressions(self):
        names = public_declarations(self.write("example.h", """
            void Read(int n = Input{}.operator[](0));
            bool first = y.operator<(z), second = false;
            int third = int{1}, fourth = 2;
            int fifth = T{} < 1, sixth, seventh;
            int eighth = a < b, ninth, tenth = c > d;
            std::enable_if_t<kWidth == 8, int> Narrow();
            constexpr bool kSame = std::is_same_v<A, B>;
        """))
        self.assertEqual(sorted(names), sorted([
            "Read", "first", "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth", "ninth", "tenth",
            "Narrow", "kSame",
        ]))

    def test_public_declarations_read_literals_shifts_and_opaque_enums(self):
        names = public_declarations(self.write("example.h", """
            inline constexpr wchar_t kQuote = L'"';
            inline constexpr char32_t kWide = U'"';
            inline constexpr const char* kScheme = "https://";
            void Open();
            struct Tracks { std::bitset<1 << 3> audio, video; };
            typedef std::bitset<1 << 3> AudioMask, VideoMask;
            std::enable_if_t<kWidth <= 8, int> Narrow();
            enum class NodeId : std::uint32_t;
            class Forward;
        """))
        self.assertEqual(sorted(names), sorted([
            "kQuote", "kWide", "kScheme", "Open", "Tracks", "Tracks::audio", "Tracks::video", "AudioMask",
            "VideoMask", "Narrow", "NodeId", "Forward",
        ]))

    def test_public_declarations_deduplicate_forward_types_in_the_same_scope(self):
        names = public_declarations(self.write("example.h", """
            namespace n {
              template<class T> struct Traits;
              struct Record;
              union Payload;
              enum class Mode : int;
              struct Outer {
                class Nested;
                struct Nested { int value; };
               protected:
                struct Protected;
               private:
                struct Private;
              };
              struct Query;
              int Query();
            }
            namespace n {
              template<class U> struct Traits {};
              struct Record { int member; };
              struct Record;
              union Payload;
              enum class Mode : int { Default };
            }
            namespace other { struct Record; }
        """))
        self.assertEqual(names, {
            "n::Traits": 1,
            "n::Record": 1,
            "n::Record::member": 1,
            "n::Payload": 1,
            "n::Mode": 1,
            "n::Mode::Default": 1,
            "n::Outer": 1,
            "n::Outer::Nested": 1,
            "n::Outer::Nested::value": 1,
            "n::Query": 2,
            "other::Record": 1,
        })

    def test_public_declarations_keep_a_primary_template_with_a_defined_specialisation(self):
        names = public_declarations(self.write("example.h", """
            template<class T> struct CodecTraits;
            template<> struct CodecTraits<int> {};
        """))
        self.assertEqual(names, {"CodecTraits": 2})

    def test_public_declarations_reject_syntax_they_cannot_inventory(self):
        for source in (
            "DECLARE_API(Player);",
            "DECLARE_API(Player) int Read();",
            "namespace n { DECLARE_API(Player) }",
            "class LUX_EXPORT Player { public: void Play(); };",
            "namespace { int Hidden(); }",
            "typedef struct { int value; } Anonymous;",
            "constexpr struct Tag { int value; } tag{};",
            "enum Mode { LIST(ENTRY) };",
            "using namespace umbra;",
            "template <class T> requires Fits<T, sizeof(void*)> struct Box { T get() const; };",
            "template <class T> requires (sizeof(T) > 1) struct Box { T get() const; };",
            "template <class T> requires Fits<T> struct Box;",
            "template <class T> struct Box {}; template <> struct Box<int>;",
            "template <class T> struct Box {}; template <class T> struct Box<T*>;",
            "class Outer { void Read(struct Hidden*); };",
            "class Outer { class Inner { struct Hidden* value; }; };",
            "void Read(void (*callback)(struct Hidden*));",
            "void Read(int n = sizeof(struct Hidden*));",
            "static_assert(sizeof(struct Hidden*) > 0);",
            "using Alias = struct Hidden*;",
            "template <struct Hidden* Value> void Read();",
            "template <class T = struct Hidden> void Read();",
            "template <typename T = Pair<int, class Hidden>> void Read();",
            "alignas(sizeof(struct Hidden*)) extern int value;",
            "struct Player::State : std::integral_constant<int, sizeof(int)> { void reset(); };",
            "struct Limits { static constexpr std::size_t (max)() noexcept { return 1; } };",
            "struct Binding { std::string (Widget::*getter)() const; };",
            "std::string (&channel_names() noexcept)[3];",
            "namespace lux { inline namespace detail { void Extension(); } }",
            "namespace lux { inline namespace internal { void Extension(); } }",
            "namespace lux::inline detail { void Extension(); }",
            "int (Parenthesised)();",
            "int first{1}, second{2};",
            'const char* kRaw = R"(raw)";',
        ):
            with self.subTest(source=source):
                with self.assertRaisesRegex(ValueError, "annot inventory"):
                    public_declarations(self.write("example.h", source))

    def test_public_declarations_see_friend_functions_in_every_section(self):
        names = public_declarations(self.write("example.h", """
            class S {
              friend int Extension(const S&) { return 1; }
              friend bool operator==(const S&, const S&) = default;
              friend class Access;
              friend void Declared(S&);
              void Hidden() {}
            };
        """))
        self.assertEqual(dict(names), {"S": 1, "S::Extension": 1, "S::operator==": 1, "S::Declared": 1})

    def test_public_declarations_see_friend_functions_declared_without_a_body(self):
        names = public_declarations(self.write("example.h", """
            class Token {
              friend void consume(Token);
             protected:
              template <typename T>
              friend void convert(Token, T);
            };
        """))
        self.assertEqual(dict(names), {"Token": 1, "Token::consume": 1, "Token::convert": 1})

    def test_public_declarations_see_friend_functions_of_private_nested_classes(self):
        names = public_declarations(self.write("example.h", """
            class S {
             public:
              auto Make();
             private:
              class Token {
               public:
                void Hidden();
                friend void consume(Token) {}
                struct Inner {
                  friend void inspect(Inner);
                  int value;
                };
              };
              struct Plain { int value; };
            };
        """))
        self.assertEqual(dict(names),
                         {"S": 1, "S::Make": 1, "S::Token::consume": 1, "S::Token::Inner::inspect": 1})

    def test_public_declarations_reject_friends_they_cannot_attribute(self):
        for source in (
            "class S {\n struct { friend void f(int) {} } member_;\n};",
            "class S {\n void Run() { struct L { friend void f(L) {} }; }\n};",
            "inline auto Make() { struct L { friend void f(L) {} }; return L{}; }",
        ):
            with self.subTest(source=source):
                with self.assertRaisesRegex(ValueError, "annot inventory"):
                    public_declarations(self.write("example.h", source))

    def test_public_declarations_reject_configuration_dependent_forms(self):
        for source in (
            "struct S {\n#ifdef X\n public:\n#else\n private:\n#endif\n void extension();\n};",
            "struct S {\n#ifdef X\n private:\n#endif\n void extension();\n};",
            "#ifdef X\nnamespace detail {\n#endif\nvoid extension();\n#ifdef X\n}\n#endif",
            "#ifndef X\nstruct S\n#else\nclass S\n#endif\n{ void extension(); };",
            "class S {\n#ifdef X\n friend\n#endif\n void extension();\n};",
            "struct S\n#ifdef X\n;\n#else\n{};\n#endif",
            "#ifdef X\nextern \"C\" {\n#endif\nvoid extension();\n#ifdef X\n}\n#endif",
            "#ifdef __cplusplus\nnamespace detail {\n#endif\nvoid extension();\n#ifdef __cplusplus\n}\n#endif",
            "#if X\nvoid extension();",
            "void extension();\n#endif",
            "#define SECTION private:\nclass S { SECTION void extension(); };",
            "#define EXAMPLE_H_ private:",
            "#define DECLARE(name) void name();",
        ):
            with self.subTest(source=source):
                with self.assertRaisesRegex(ValueError, "annot inventory"):
                    public_declarations(self.write("example.h", source))

    def test_public_declarations_keep_every_self_contained_conditional_branch(self):
        names = public_declarations(self.write("example.h", """
            #ifndef EXAMPLE_H_
            #define EXAMPLE_H_
            #ifdef __cplusplus
            extern "C" {
            #endif
            #define EXAMPLE_VERSION 2u
            struct S {
             public:
            #ifdef X
              void Extension();
            #elif Y
              class Nested { private: int hidden_; };
            #else
              void Fallback();
            #endif
            };
            #ifdef __cplusplus
            }
            #endif
            #endif
        """))
        self.assertEqual(dict(names), {
            "EXAMPLE_VERSION": 1,
            "S": 1,
            "S::Extension": 1,
            "S::Nested": 1,
            "S::Fallback": 1,
        })

    def install_root(self, rule, header="example.h"):
        source = self.directory / "umbra/example"
        (source / "include/umbra/example").mkdir(parents=True, exist_ok=True)
        (source / "include/umbra/example" / header).write_text("int Read();", encoding="utf-8")
        (source / "CMakeLists.txt").write_text(rule, encoding="utf-8")
        return [name for name, _ in installed_headers(self.directory)]

    def test_supported_install_rules_are_accepted(self):
        self.assertEqual(self.install_root("""
            # install(FILES ignored.h DESTINATION include)
            install(TARGETS example EXPORT LuxTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
            INSTALL(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
            install(EXPORT LuxTargets DESTINATION "${_package}")
            install(FILES "${CMAKE_CURRENT_BINARY_DIR}/LuxConfig.cmake" DESTINATION "${_package}")
            message(STATUS "install(FILES quoted.h)")
            cmake_language(DEFER DIRECTORY "${PROJECT_SOURCE_DIR}" CALL lux_write_link_graph "${_graph}")
            cmake_language(CALL lux_write_link_graph "${_graph}")
        """), ["umbra/example/example.h"])

    def test_an_unsupported_public_header_install_rule_fails(self):
        for rule in (
            'install(FILES installed.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/umbra")',
            'install(FILES ${headers} DESTINATION "${_package}")',
            'install(DIRECTORY public/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")',
            'install(DIRECTORY include DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")',
            'install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/extra")',
            'install(TARGETS example FILE_SET HEADERS)',
            'set_target_properties(example PROPERTIES PUBLIC_HEADER installed.h)',
            'file(INSTALL installed.h DESTINATION "${CMAKE_INSTALL_PREFIX}/include")',
            'install(SCRIPT copy_headers.cmake)',
            'install(FILES api.cmake DESTINATION include/lux RENAME opaque.h)',
            'install(FILES api.cmake RENAME opaque.h DESTINATION include/lux)',
            'install(FILES "api.h;api.cmake" DESTINATION include/lux)',
            'install(FILES ${headers}.cmake DESTINATION include/lux)',
            'cmake_language(CALL install FILES api.h DESTINATION include/lux)',
            'cmake_language(EVAL CODE "install(FILES api.h DESTINATION include/lux)")',
            'set(rule install)\ncmake_language(CALL ${rule} FILES demo.h DESTINATION include/lux)',
            'cmake_language(EVAL CODE "${rule}(FILES demo.h DESTINATION include/lux)")',
            'cmake_language(DEFER CALL ${rule} FILES demo.h DESTINATION include/lux)',
            'cmake_language(CALL cmake_language CALL ${rule} FILES demo.h DESTINATION include/lux)',
            'cmake_language(${mode} ${rule} FILES demo.h DESTINATION include/lux)',
        ):
            with self.subTest(rule=rule):
                with self.assertRaisesRegex(ValueError, "unsupported"):
                    self.install_root(rule)

    def test_an_unrecognised_installed_file_fails(self):
        with self.assertRaisesRegex(ValueError, "not a recognised header"):
            self.install_root('install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")',
                              header="list.inc")

    def test_install_rules_outside_the_project_are_ignored(self):
        for name, marker in (("build", None), ("out", "CMakeCache.txt"), ("vcpkg", ".vcpkg-root"), ("sdk", ".git")):
            checkout = self.directory / name
            checkout.mkdir()
            (checkout / "CMakeLists.txt").write_text("install(FILES a.h DESTINATION include)", encoding="utf-8")
            if marker:
                (checkout / marker).write_text("", encoding="utf-8")
        self.assertEqual(list(installed_headers(self.directory)), [])

    def test_an_installed_header_that_the_scan_missed_fails(self):
        for name, _ in installed_headers(kotlin_coverage.ROOT):
            header = self.directory / name
            header.parent.mkdir(parents=True, exist_ok=True)
            header.write_text("", encoding="utf-8")
        kotlin_coverage.check_installed_headers(self.directory)
        (self.directory / "lux").mkdir(exist_ok=True)
        self.write("lux/demo.h", "")
        with self.assertRaisesRegex(RuntimeError, "coverage scan did not find: lux/demo.h"):
            kotlin_coverage.check_installed_headers(self.directory)

    def test_a_missing_installed_header_directory_fails(self):
        with self.assertRaisesRegex(RuntimeError, "No installed headers"):
            kotlin_coverage.check_installed_headers(self.directory / "include")

    def test_a_bound_error_missing_from_the_kotlin_baseline_fails(self):
        api = kotlin_coverage.KOTLIN_API.read_text(encoding="utf-8")
        field = "\tpublic static final field CodecUnsupported Lcat/lux/ErrorCode;\n"
        self.assertIn(field, api)
        self.assert_report_fails("KOTLIN_API", self.write("lux-core.api", api.replace(field, "")),
                                 "missing Kotlin members in ErrorCode: kCodecUnsupported$")

    def test_a_missing_kotlin_error_class_fails(self):
        api = kotlin_coverage.KOTLIN_API.read_text(encoding="utf-8").replace(
            "class cat/lux/ErrorCode ", "class cat/lux/FailureCode ")
        self.assert_report_fails("KOTLIN_API", self.write("lux-core.api", api),
                                 "name a missing Kotlin class: ErrorCode$")

    def test_bound_c_error_constants_are_checked_against_kotlin(self):
        classification = {"kotlin": "ErrorCode", "symbols": {"": "LUX_ERROR_CODEC_UNSUPPORTED"}}
        kotlin_coverage.check_generated_bindings("error_codes.h", classification,
                                                 {"ErrorCode": {"CodecUnsupported"}})
        with self.assertRaisesRegex(RuntimeError, "LUX_ERROR_CODEC_UNSUPPORTED"):
            kotlin_coverage.check_generated_bindings("error_codes.h", classification, {"ErrorCode": set()})

    def test_an_unbound_c_function_fails(self):
        header = kotlin_coverage.C_API_HEADER.read_text(encoding="utf-8")
        header += "\nlux_status lux_player_rewind(lux_handle player);\n"
        self.assert_report_fails("C_API_HEADER", self.write("c_api.h", header),
                                 "neither bound by JNI nor excluded: lux_player_rewind")

    def test_a_function_named_only_in_a_message_is_not_bound(self):
        self.write("bindings.cc", 'Report("lux_player_play \\" lux_player_pause");\nlux_player_load(player);\n')
        self.assertEqual(kotlin_coverage.jni_identifiers(self.directory), {"lux_player_load"})

    def test_an_exclusion_for_a_bound_function_fails(self):
        exclusions = dict(kotlin_coverage.C_API_EXCLUSIONS, lux_player_play="Not bound.")
        self.assert_report_fails("C_API_EXCLUSIONS", exclusions, "Stale C ABI exclusions: lux_player_play")

    def test_surfaces_distinguish_getters_setters_and_functions(self):
        api = self.write("lux-core.api", "\n".join([
            "public final class cat/lux/core/LuxSample {",
            "\tpublic fun <init> ()V",
            "\tpublic final fun getVolume ()D",
            "\tpublic final fun isAtLiveEdge ()Z",
            "\tpublic final fun load ()V",
            "}",
            "",
        ]))
        classes = kotlin_coverage.kotlin_api(api)
        for surface in ("LuxSample", "LuxSample.<init>", "LuxSample.volume",
                        "LuxSample.isAtLiveEdge", "LuxSample.load"):
            self.assertTrue(kotlin_coverage.is_reachable(surface, classes), surface)
        for surface in ("LuxSample.volume=", "LuxSample.pause", "LuxOther", "LuxOther.load"):
            self.assertFalse(kotlin_coverage.is_reachable(surface, classes), surface)


if __name__ == "__main__":
    unittest.main()

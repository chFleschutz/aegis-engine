# A field is registered beside its member by a macro that repeats its name

Decided 2027-01-01.

A type declares a registered field where its member is, and registering the type registers them all:

```cpp
AEGIS_FIELD(speed, .min = 0.0, .unit = "m/s") float speed{ 6.0f };
```

Before, a field was a member in the class and a `.field("speed", &T::speed)` in a function below it, and a forgotten second
half was silent: the field was neither saved nor shown. The name is still written out beside the member's, because it is the file
format: scene files and save games hold it, so renaming a member must not silently rename it. A macro name that no longer
matches its member is a compile error, which is where the author decides about the old files (`.formerly`).
→ [#1202](https://github.com/chFleschutz/aegis-engine/issues/1202).

**Considered options**
- *Explicit `.field()` calls only:* they stay, for accessors (`property`) and types the engine doesn't own, but as the one
  form they keep the silent mistake.
- *A macro without the name* (`AEGIS_FIELD(.min = 0.0) float speed`): standard C++ gives a macro no way to see the
  declaration after it. Putting the whole declaration into the macro's arguments hides it from readers, clang-format
  and clangd.
- *glaze, Boost.PFR or reflect-cpp* (names taken from aggregates): they need a plain struct, and a script has a base class,
  virtual functions and private members. Every member would be a field unless it is marked, where most members of a
  script are not, and renaming one would silently change the files.
- *C++26 reflection with annotations:* Clang 22 does not have it. It could replace the macro's inside later, and the name
  would still be written out in the annotation.

**Consequences**
- The macro is in a header, `aegis/reflect/field.h`, included before the imports: a module exports no macro. What it
  expands to (`FieldAccess`, `FieldRank`) is exported by `aegis.reflect` only for it.
- It is standard C++ and adds no data: overloads whose result types count the fields, so a class has a limit (250).
- C++ has no list of a class's bases, so a class with fields whose base has some too names it (`AEGIS_FIELDS_OF`). Leaving
  it out is a compile error, except in a class template whose base depends on its parameters, where nothing can tell.
- A misspelt name or a missing `AEGIS_FIELDS_OF` shows when the type is registered, not where it is declared.
- What an option can't say (a condition on another field, a migration) goes in the type's static `describe`.

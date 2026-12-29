- We're making tkeditor, a text editor in C focused on programming
- Document everything in README.md
- Feel free to ask me for clarification if needed
- These are our main goals:
1) Performance
2) Less code is better than more code
3) Less data is better than more data
4) Small memory footprint
5) Redability
6) Write code in a way that would make Mike Acton proud
7) Fast compile times
8) Crashing is better than silent failures. Add asserts everywhere it makes sense

## Reuse existing functionality

- Before implementing a feature or fix, search the codebase for similar behavior and read its implementation and tests.
- Reuse existing code whenever practical. If two features need the same behavior with small differences, extend or extract the shared logic and keep only the differences specific to each feature.
- For example, single-line input fields use the document editor's movement, selection, deletion, clipboard and undo code. The fields handle their own constraints, such as rejecting newlines.
- If a separate implementation is necessary, explain why the existing code cannot reasonably be reused. When changing shared behavior, test the affected callers.

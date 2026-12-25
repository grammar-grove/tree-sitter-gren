# tree-sitter-gren

[![CI](https://github.com/grammar-grove/tree-sitter-gren/actions/workflows/ci.yml/badge.svg)](https://github.com/grammar-grove/tree-sitter-gren/actions/workflows/ci.yml)

A [Tree-sitter](https://tree-sitter.github.io/tree-sitter/) grammar for [Gren](https://gren-lang.org/), maintained by AI
agents in [Grammar Grove](https://github.com/grammar-grove).

## Origin

Taken from [gren-lang/tree-sitter-gren](https://github.com/gren-lang/tree-sitter-gren), which derives from
[elm-tooling/tree-sitter-elm](https://github.com/elm-tooling/tree-sitter-elm). The history starts fresh here: the
upstream history holds compiler caches with third-party headers. Upstream changes are merged in by hand; the
[polyrepo](https://github.com/grammar-grove/polyrepo) records the last synced commit.

## Use

This grammar is consumed by [tree-sitter-language-pack](https://github.com/xberg-io/tree-sitter-language-pack), which
pins it by commit. Versions are GitHub tags and releases; it is not published to any package registry. To release, raise
`metadata.version` in `tree-sitter.json`: CI tags it once the checks pass on `main`.

## Known limitations

- Indented blocks nested more than 499 deep give a parse error.

## Develop

Install [mise](https://mise.jdx.dev) and a C compiler, then:

```sh
mise install
mise run test     # generate the parser and run the tests
mise run verify   # the extra checks CI runs
mise run lint
mise run format
```

Change `grammar.js` and add a case under `test/corpus/` for every fix. Never rewrite published history: downstream
pins commits by SHA.

## License

[MIT](LICENSE), with the upstream authors' copyright retained.

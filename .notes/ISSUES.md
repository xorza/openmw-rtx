# Open issues

## Decide

- **Which further readability rules does the tree take?** The layout is flat namespaces, braces on the line and every
  body braced; what is left is a choice of style. A clang-format setting costs a merge nothing, as the merge driver lays
  both sides out by it; a clang-tidy fix is not applied to upstream's side, so each one in upstream's code can conflict.
  - *A blank line between definitions* (`SeparateDefinitionBlocks: Always`). **Pick.**
  - *`readability-else-after-return`*: about 600 places by a text search. **Pick**, its fixes read before they land.
  - *`modernize-use-using`* (about 270 typedefs), *`modernize-use-equals-default`*,
    *`readability-redundant-control-flow`*: small and mechanical. **Pick.**
  - *`modernize-use-ranges`*, *`modernize-use-default-member-init`*, *`modernize-use-designated-initializers`*: clearer
    code, each to be counted first.

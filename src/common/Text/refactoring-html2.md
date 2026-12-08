# Refactor HTML2 layout

## Existing code locations
For this refactor note these existing source locations of interest:

- lgi/trunk/src/common/Text/Html2.cpp
    - has a `LTag::NewFlow` function that we'll be implementing. it's job will be to
      layout the tree of `LTag` elements giving each a size and position.
        - it uses the `LNewFlow` class that currently doesn't have many members, add
          those members as you see fit.
    - there is an `LTag::OldFlow` that has a buggy difficult to work with layout
      algorithm. it can be used a reference, but bugs should not be carried over.
      this is a clean sheet redesign of the layout algorithm.
    - each `LTag` element inherits from `LCssBox<>` (`LRectF` based) which defines the margin/border/padding
      of block elements. these values should be used in the layout.
- lgi/trunk/include/lgi/common/Css.h
    - this is the existing CSS library.

## Planning

Use the CSS specifications as the source of truth, with MDN as a more approachable explanation when a rule is hard to parse. The old layout code is useful for finding existing behavior and call sites, but it is not normative: do not preserve a behavior just because `OldFlow` has it.

Useful references:

- [CSS 2.1, Visual formatting model](https://www.w3.org/TR/CSS2/visuren.html) - normal flow, block and inline formatting contexts, floats, and positioning.
- [CSS 2.1, Box model](https://www.w3.org/TR/CSS2/box.html) - content, padding, border, margin, sizing, and margin collapsing.
- [CSS Display Level 3](https://www.w3.org/TR/css-display-3/) - display values and formatting-context terminology.
- [CSS Sizing Level 3](https://www.w3.org/TR/css-sizing-3/) - intrinsic sizes and min/max sizing.
- [MDN: Introduction to the CSS box model](https://developer.mozilla.org/en-US/docs/Web/CSS/CSS_box_model/Introduction_to_the_CSS_box_model) - concise explanatory overview.

## Initial layout rules

Treat these as the first behavior checklist for `NewFlow`. Record any deliberate deviation here before implementing it.

1. **Box dimensions:** Lay out the content, padding, border, and margin areas separately. Under the default `content-box` model, a specified width/height applies to the content box; padding and border add to the outer size. `LCssBox<TRect>::SetStyle` resolves the four sides, but layout still has to combine them with the content size.
2. **Containing block:** Resolve percentage lengths against the appropriate containing-block dimension, not the child's own size. Keep the available content width and the containing block distinct where they differ.
3. **Block flow:** In normal flow, block boxes are stacked in source order. An `auto` block width fills the available inline space after margins, padding, and borders are accounted for. An `auto` height is generally determined by laid-out content, subject to min/max constraints.
4. **Vertical margins:** Adjacent vertical margins of normal-flow block boxes can collapse; the resulting gap is not always the sum of both margins. Define and test the supported collapsing cases, including parent/child boundaries, rather than implementing simple addition by default.
5. **Inline flow:** Inline content is laid out into line boxes and wraps at available break opportunities. A line's height and the placement of inline-level boxes depend on font metrics and `vertical-align`; do not treat inline children as vertically stacked blocks.
6. **Replaced elements:** Images and other replaced content can contribute intrinsic width, height, and aspect ratio when CSS dimensions are `auto`. Explicit dimensions and min/max constraints still apply.
7. **Display:** `display: none` removes the element and its descendants from layout. Block, inline, and inline-block participate in different formatting behavior; map only values the engine actually supports and document any fallback mapping.
8. **Coordinates and bounds:** Child positions are relative to a clearly defined parent/content origin. Report the outer bounds consistently so parent sizing, hit testing, and painting agree about margin, border, and padding.

## Scope and sequence

Start with normal-flow block and inline layout plus the box model. Add focused cases for block sizing, nested blocks, text wrapping, inline replaced elements, and margins. Then handle tables and other existing supported display modes. Floats, positioned layout, flexbox, and grid should each be explicit follow-up milestones; they have separate interaction rules and should not be approximated as ordinary blocks without recording that limitation.

For each rule, add a small input document and assert resulting element rectangles (and line breaks where relevant). Compare expected behavior with the cited specification; browser output can be a practical cross-check, but should not silently replace a decision about which spec behavior this engine supports.
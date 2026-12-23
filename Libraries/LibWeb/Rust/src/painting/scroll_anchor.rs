/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! personal: The box that keeps its place on the screen when content above it changes its size.
//! https://drafts.csswg.org/css-scroll-anchoring/

use crate::css::computed_value_types::ComputedLengthPercentageOrAuto;
use crate::css::css_enums::overflow_anchor;
use crate::css::css_pixels::CssPixels;
use crate::layout::node_data::NodeSlotId;
use crate::layout::node_facts;
use crate::painting::host::FfiScrollAnchor;
use crate::painting::paint_read::PaintRead;
use crate::painting::{paintable_geometry, style_queries};
use std::hash::{DefaultHasher, Hash, Hasher};

pub(crate) fn no_anchor() -> FfiScrollAnchor {
    FfiScrollAnchor {
        slot: NodeSlotId::INVALID,
        top: CssPixels::from_raw(0),
        styles: 0,
    }
}

/// The first box below `parent` that is in view between `top` and `bottom`, as deep in the tree as it takes for the
/// box not to begin above the view.
// https://drafts.csswg.org/css-scroll-anchoring/#candidate-examination
// ponytail: walks past every sibling above the view each time the page has been scrolled; search the siblings by their
//           position if that shows up in a profile of a very long page.
pub(crate) fn select(
    arena: &impl PaintRead,
    parent: NodeSlotId,
    top: CssPixels,
    bottom: CssPixels,
) -> Option<NodeSlotId> {
    for slot in arena.children(parent) {
        let Some(kind) = arena.node_kind_if_live(slot) else {
            continue;
        };
        if node_facts::kind_is_text(kind) || arena.node_is_generated_for_pseudo_element(slot) {
            continue;
        }
        let Some(style) = arena.node_style_if_live(slot) else {
            continue;
        };
        if style.misc_interaction().overflow_anchor == overflow_anchor::NONE
            || style_queries::is_fixed_position(arena, slot)
            || style_queries::is_sticky_position(style)
        {
            continue;
        }
        if !node_facts::kind_is_box(kind) || !arena.paintable_row_is_populated(slot) {
            if let Some(anchor) = select(arena, slot, top, bottom) {
                return Some(anchor);
            }
            continue;
        }
        let rect = paintable_geometry::absolute_border_box_rect(arena, slot);
        let is_scroll_container = style_queries::is_scroll_container(arena, slot);
        // Content can hang out of a box, such as out of a body that is as tall as the window.
        let mut end = rect.y + rect.height;
        if !is_scroll_container && let Some(overflow) = paintable_geometry::scrollable_overflow_rect(arena, slot) {
            end = end.max(overflow.y + overflow.height);
        }
        if end <= top || rect.y >= bottom {
            continue;
        }
        let can_be_anchor = rect.height > CssPixels::from_raw(0) && !style_queries::is_anonymous(arena, slot);
        if can_be_anchor && rect.y >= top {
            return Some(slot);
        }
        // What is inside a scroll container moves with that container's own scrolls.
        if !is_scroll_container
            && !style_queries::is_replaced_box(arena, slot)
            && let Some(anchor) = select(arena, slot, top, bottom)
        {
            return Some(anchor);
        }
        if can_be_anchor && rect.y + rect.height > top {
            return Some(slot);
        }
    }
    None
}

pub(crate) fn measure(arena: &impl PaintRead, slot: NodeSlotId) -> FfiScrollAnchor {
    if !arena.paintable_row_is_populated(slot) {
        return no_anchor();
    }
    FfiScrollAnchor {
        slot,
        top: paintable_geometry::absolute_border_box_rect(arena, slot).y,
        styles: styles_that_move(arena, slot),
    }
}

// https://drafts.csswg.org/css-scroll-anchoring/#suppression-triggers
fn styles_that_move(arena: &impl PaintRead, slot: NodeSlotId) -> u64 {
    let mut hasher = DefaultHasher::new();
    let hash_length = |hasher: &mut DefaultHasher, length: &ComputedLengthPercentageOrAuto| {
        (length.is_auto, length.inline_form, length.inline_value).hash(hasher);
    };
    for ancestor in std::iter::successors(Some(slot), |&slot| arena.node_parent_if_live(slot)) {
        // A box the build wraps around others comes and goes with them.
        if style_queries::is_anonymous(arena, ancestor) {
            continue;
        }
        let Some(style) = arena.node_style_if_live(ancestor) else {
            continue;
        };
        style.position().hash(&mut hasher);
        style.misc_interaction().overflow_anchor.hash(&mut hasher);
        let surround = style.surround();
        hash_length(&mut hasher, &surround.margin.top);
        hash_length(&mut hasher, &surround.padding.top);
        hash_length(&mut hasher, &surround.inset.top);
    }
    hasher.finish()
}

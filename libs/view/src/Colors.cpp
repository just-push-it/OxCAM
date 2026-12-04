// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/view/Colors.hpp"

namespace ocam::view {

std::uint32_t Colors::forMove(toolpath::FeedClass feedClass) const {
    using toolpath::FeedClass;
    switch (feedClass) {
    case FeedClass::Rapid:
        return rapid;
    case FeedClass::Cut:
        return cut;
    case FeedClass::Plunge:
        return plunge;
    case FeedClass::Ramp:
        return ramp;
    case FeedClass::LeadIn:
    case FeedClass::LeadOut:
        return lead;
    case FeedClass::Link:
        return link;
    case FeedClass::Probe:
        return probe;
    }
    return cut;
}

} // namespace ocam::view

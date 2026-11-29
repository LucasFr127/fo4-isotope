// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Andrea Volpato
// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/runtime/params_builder.py
// Modified by FO4Isotope on 2026-11-29: the spektrafilm tone mapper's lookup of
// its compiled films and papers and of each pair's neutral print filters, which
// params_builder.py reads from spektrafilm's database. The CommonLib exceptions
// do not apply to this file.

#include "FilmStocks.hpp"

#include "FilmData.generated.hpp"
#include "FilmStocks.generated.hpp"

namespace fo4hdr::film {

static_assert(stocks::kNegatives.size() == kSpektrafilmFilmCount);
static_assert(stocks::kPrints.size() == kSpektrafilmPrintCount);
static_assert(data::kNeutralPrintFilters.size() == kSpektrafilmPrintCount);
static_assert(data::kNeutralPrintFilters[0].size() == kSpektrafilmFilmCount);

const NegativeStock* FindNegativeStock(SpektrafilmFilm film) noexcept
{
    const auto index = static_cast<std::size_t>(film);
    return index < stocks::kNegatives.size() ? stocks::kNegatives[index] : nullptr;
}

const PrintStock* FindPrintStock(SpektrafilmPrint print) noexcept
{
    const auto index = static_cast<std::size_t>(print);
    return index < stocks::kPrints.size() ? stocks::kPrints[index] : nullptr;
}

const Vec3* FindNeutralPrintFilters(SpektrafilmFilm film, SpektrafilmPrint print) noexcept
{
    const auto filmIndex = static_cast<std::size_t>(film);
    const auto printIndex = static_cast<std::size_t>(print);
    if (filmIndex >= kSpektrafilmFilmCount || printIndex >= kSpektrafilmPrintCount) return nullptr;
    return &data::kNeutralPrintFilters[printIndex][filmIndex];
}

}  // namespace fo4hdr::film

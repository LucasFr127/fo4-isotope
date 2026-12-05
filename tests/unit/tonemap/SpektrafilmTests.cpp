// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"
#include "reference/OperatorLutTestSupport.hpp"

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Spektrafilm.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "SpektrafilmOracle.generated.hpp"
#include "TestHarness.hpp"
#include "film/FilmData.generated.hpp"
#include "film/FilmModel.hpp"
#include "film/FilmStocks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace fo4hdr::tests {
namespace {

struct OracleVector
{
    film::Vec3 input;
    film::FilmStages sdr;
    film::Vec3 hdrBase;
};

// spektrafilm 3bb2c2d2's pointwise chain (its lut_mode, with the scanner's
// white and black corrections on) for Kodak Portra 400 printed on Kodak Portra
// Endura, from linear BT.709: the SDR rendition's values at its pipeline taps
// (log_e_film, cmy_film, log_e_print, cmy_print, rgb_out), compressed into
// BT.709 with the lightness roll-off, and the scan compressed into BT.2020
// without it, which the HDR rendition used until it kept the roll-off.
constexpr std::array<OracleVector, 25> kOracle{{
    {{0.0, 0.0, 0.0},
        {{-10.0, -10.0, -10.0},
            {0.0, 0.0, 0.0},
            {0.8185923738303991, 0.871664678321732, 0.891756453845811},
            {2.345924776208978, 1.9450807509058483, 1.8119838686588217},
            {0.0007678291332922709, 0.0008348104175021677, 0.0011080942211221343}},
        {0.0008046225254670507, 0.0008332872766917801, 0.0010784661309052232}},
    {{0.00795495128834866, 0.00795495128834866, 0.00795495128834866},
        {{-1.358682609476307, -1.3687905700247738, -1.40135138083795},
            {0.04472137630912133, 0.06482542488549706, 0.09190116413414655},
            {0.7642027494947377, 0.7922582662818148, 0.7987804540849547},
            {2.311032088861333, 1.896438989094487, 1.8006684795737309},
            {0.0011874687485471627, 0.001337409489928662, 0.0016680764251925549}},
        {0.0012576573762567694, 0.0013308061957089735, 0.0016310991548257566}},
    {{0.12727922061357855, 0.12727922061357855, 0.12727922061357855},
        {{-0.1545626277502864, -0.1646705883206501, -0.19723139920792984},
            {0.6098442637573911, 0.6322541998191324, 0.7466853657265098},
            {0.10985547567810497, 0.11385851723160285, 0.12799123575741042},
            {0.9449611520691971, 0.7887053766490656, 0.8085158613011624},
            {0.09849741030773818, 0.10141669007077415, 0.0988825643522243}},
        {0.09947536179107415, 0.10118618223402065, 0.0990992879025993}},
    {{0.184, 0.184, 0.184},
        {{0.005497687968823791, -0.004610272601989353, -0.037171083490792414},
            {0.6929305525137517, 0.7046101323519874, 0.832637121727413},
            {0.01799675304177216, 0.02770074149832136, 0.04038208983681029},
            {0.6986324243915604, 0.594948609173675, 0.6005001053043446},
            {0.17834271454065156, 0.17774499085733167, 0.17688486871430634}},
        {0.17808275049789, 0.17777651896450422, 0.176984467100139}},
    {{0.5091168824543142, 0.5091168824543142, 0.5091168824543142},
        {{0.4474973635311808, 0.43738940295972223, 0.40482859206873734},
            {0.9229154144307369, 0.9249284658255187, 1.0906954745310904},
            {-0.23214660169117762, -0.23399628174052367, -0.22144062678859344},
            {0.24883033681080918, 0.19733105475396268, 0.18955150590429856},
            {0.5133170652096739, 0.5344203455444662, 0.5433669853755771}},
        {0.5307306094426476, 0.5423329140542973, 0.5514518309328237}},
    {{2.0364675298172568, 2.0364675298172568, 2.0364675298172568},
        {{1.0495573548475194, 1.0394493942757872, 1.0068885833838759},
            {1.2697695699146234, 1.2258138213181762, 1.4438558793461447},
            {-0.5915983487646561, -0.5896008710634607, -0.578798941388632},
            {0.021819190421382615, 0.017019729502594522, 0.015168932760400145},
            {0.7426472469704454, 0.7450033763770622, 0.7357360144225427}},
        {0.9091375096991786, 0.9103537737840615, 0.9007971551721126}},
    {{32.58348047707611, 32.58348047707611, 32.58348047707611},
        {{2.253677337499812, 2.243569376927994, 2.211008566035793},
            {1.8983987567540659, 1.7416498183340492, 2.0854912400345627},
            {-1.1931751137722455, -1.1981219732812325, -1.2190862134948253},
            {9.209845272522767E-06, 6.047365722387992E-06, 3.0819210225331076E-06},
            {0.7615155324431077, 0.7601329263087494, 0.7458151825564323}},
        {0.9572111639851599, 0.9560762321572704, 0.9407928379712924}},
    {{2085.342750532871, 2085.342750532871, 2085.342750532871},
        {{4.05985731148346, 4.049749350911637, 4.017188540019418},
            {1.9911075627136585, 1.7988370707022954, 2.1628169629781153},
            {-1.2746533540787204, -1.2656932106535805, -1.2960414783359042},
            {2.183552003953887E-06, 1.8123013181597702E-06, 7.627895788767978E-07},
            {0.7615232170681434, 0.7601363517567343, 0.7458141531797433}},
        {0.9572261089148711, 0.9560885100149376, 0.9408001164775538}},
    {{0.0001, 0.0001, 0.0001},
        {{-3.2593200561786166, -3.269428014892433, -3.3019888194967573},
            {0.0, 0.0, 0.0},
            {0.8185923738303991, 0.871664678321732, 0.891756453845811},
            {2.345924776208978, 1.9450807509058483, 1.8119838686588217},
            {0.0007678291332922709, 0.0008348104175021677, 0.0011080942211221343}},
        {0.0008046225254670507, 0.0008332872766917801, 0.0010784661309052232}},
    {{0.18, 0.0, 0.0},
        {{-0.10341977851842338, -1.2861153605384639, -1.5096319430039917},
            {0.7925780121601355, 0.03572740026032271, 0.022942668568655507},
            {0.009349619321552675, 0.8414221365884084, 0.8509707004108795},
            {0.6780960202848544, 1.9277409372278673, 1.8080027167873207},
            {0.13490508007293403, 0.00916780546708229, 0.006226070411003361}},
        {0.09026197595901247, 0.016756298698794053, 0.007661297533607669}},
    {{0.0, 0.18, 0.18},
        {{-0.4715251095887632, -0.01401160495093295, -0.07322815289556861},
            {0.3854399443966403, 0.7784126305028487, 0.8772596704940582},
            {0.35022751180198464, -0.06018681470412833, 0.004084079863877874},
            {1.6687154815022425, 0.42867056425443495, 0.5242685479443323},
            {0.009045598753683597, 0.1613837972133785, 0.17530033744930995}},
        {0.04587725060570128, 0.1608797308931524, 0.19052263888285706}},
    {{0.0, 0.0, 0.5},
        {{-0.9872700212595286, -0.355211901061905, 0.3659329378683515},
            {0.07205854107658877, 0.5683540647469111, 1.4833972458601095},
            {0.7171253974073948, 0.14363251553039852, -0.4961707491594682},
            {2.2748104525818302, 0.860919908090488, 0.03086140415257685},
            {0.0067080261884897244, 0.0692061059340677, 0.29036360492435054}},
        {0.02653296386005935, 0.061850616209639456, 0.38377933515949686}},
    {{0.0, 1.0, 1.0},
        {{0.2732023852024621, 0.730715889908981, 0.6714993419589725},
            {0.7593192960399314, 1.171652495729206, 1.337064057113136},
            {-0.07611063450026549, -0.5250462556276964, -0.45759725677913016},
            {0.4933704180630265, 0.029595021520231635, 0.04186018512822647},
            {0.20858805078323087, 0.7002389581824133, 0.7696462185647314}},
        {0.40550611065319253, 0.6945939728134521, 0.7875889730316709}},
    {{16.0, 0.0, 0.0},
        {{1.8454276989797085, 0.6627321161843304, 0.43921553316026485},
            {1.8598932931732395, 0.8204671552634033, 0.7985960472016873},
            {-0.9708271837013391, -0.08224715106050369, 0.03334323660282882},
            {0.0002881590356360788, 0.3926015376589437, 0.5853166070669591},
            {0.917542398783895, 0.3763258136811106, 0.21882665886950578}},
        {0.7409085093993054, 0.40512707936676523, 0.22223799021617172}},
    {{1.1393843929762757, 1.9758151369785633, 0.12652857865202716},
        {{0.7900883606627087, 0.9512299913102592, 0.14896793649440113},
            {1.1639678586832052, 1.318700175256443, 0.6946131130293877},
            {-0.4910412653235347, -0.5501341249596834, 0.11839867510147867},
            {0.050084691547547674, 0.024043498366569424, 0.7845423044384511},
            {0.8324979657427237, 0.6946459400027263, 0.10540431764378791}},
        {0.8433247224229448, 0.7767927671422803, 0.17958284528706972}},
    {{11.931600189534308, 2.8504429352906344, 0.8223304175474746},
        {{1.7156414333830152, 1.1647841861435697, 0.7898257686397001},
            {1.7608729313220557, 1.2207772939579908, 1.0511238988897775},
            {-0.9995242312063177, -0.5351188827582094, -0.23104690949296602},
            {0.00019234730408109366, 0.027253013971085226, 0.1800189212309382},
            {0.8262179232821409, 0.7292028565624696, 0.4819407212934343}},
        {0.931550220965475, 0.8785141858674096, 0.6226756997152586}},
    {{0.8609995975203266, 0.6825451757150669, 0.011689549214738136},
        {{0.5787282892470076, 0.48441632379564464, -0.3414045886621501},
            {1.0854203376705887, 1.037565482339119, 0.3343730414570512},
            {-0.38979105611780895, -0.21253208324297884, 0.48561883570128284},
            {0.10191492464925231, 0.2197082258686139, 1.6132963770710744},
            {0.7801736041005436, 0.4371523964601453, 0.028151971026436625}},
        {0.6570478334264851, 0.4538344999705345, 0.04999895821936624}},
    {{0.05068640866537459, 0.6242861971348045, 0.16310137062205715},
        {{0.0524790570408486, 0.4767338469851948, -0.045472835617673464},
            {0.6956689762960043, 1.097461732644888, 0.7351613709922844},
            {-0.0020658749842130198, -0.3638141891299099, 0.10493882791871602},
            {0.6509849321802688, 0.0945360158589828, 0.7509036939179298},
            {0.1807856440266195, 0.5154462445269233, 0.13354797035779542}},
        {0.28710408828423484, 0.4895457827213777, 0.1650190188385967}},
    {{1.5827610512846788, 6.914972465604044, 26.697761941620644},
        {{1.3485304523462627, 1.7267070979407564, 2.1098655944807456},
            {1.3502874612182287, 1.6034981200508482, 2.115383552465602},
            {-0.6995680505400763, -1.0549845817394499, -1.202899852669678},
            {0.007743985212785983, 6.136881600254116E-05, 4.157305642457134E-06},
            {0.7485922766117822, 0.7612518577089425, 0.7490497461878216}},
        {0.943964381319585, 0.9519633134729806, 0.9397972920022398}},
    {{0.27489311165246916, 11.766444347544653, 34.13825741244748},
        {{1.4577174912121302, 1.910653317789529, 2.2103394555054123},
            {1.414821235725192, 1.6832546461211781, 2.1239669466221818},
            {-0.7659141377447231, -1.1416825387936287, -1.221232457772009},
            {0.0038141494472529987, 1.562788759881201E-05, 2.9843521644468796E-06},
            {0.755127560179421, 0.7607091724264534, 0.7474036657598124}},
        {0.9506802508219321, 0.9540838500352158, 0.9403103892318133}},
    {{0.42, 0.27, 0.19},
        {{0.3147741693435264, 0.14563932184140438, -0.0025531708256235977},
            {0.8850575398559158, 0.7652266086997723, 0.7885621932354644},
            {-0.18086439645967936, -0.032569781280845304, 0.07125428397836017},
            {0.31725947458843473, 0.477140915599639, 0.6701592135623433},
            {0.46595990923162844, 0.2635190645058029, 0.15471173848156003}},
        {0.38590491634255475, 0.2762391903772869, 0.1692664729578678}},
    {{0.12, 0.16, 0.06},
        {{-0.17410665018086904, -0.11174252639039792, -0.4858120068080432},
            {0.6140337919944568, 0.7006838715132252, 0.4707989594393466},
            {0.10371443779672226, 0.07096085212406056, 0.38306738796739853},
            {0.9270340561453443, 0.6887529052002245, 1.4422436997997283},
            {0.11608070425829574, 0.10866697226436756, 0.021123281725200924}},
        {0.10968616844672957, 0.10828994111557344, 0.029085597180554885}},
    {{0.18, 0.25, 0.4},
        {{0.05812043654458168, 0.1661539656109576, 0.29312636992860475},
            {0.6928186354953465, 0.7870402721966328, 1.113800663374737},
            {0.012155937208419627, -0.08503827961922325, -0.22323432293725756},
            {0.6847608505096742, 0.38807749544760994, 0.18770322029572586},
            {0.15484934192394234, 0.30162744209871734, 0.5041186753626024}},
        {0.2177089676140845, 0.2938796088433966, 0.48268498661344245}},
    {{65504.0, 0.0, 0.0},
        {{5.457575537305575, 4.274879954501378, 4.051363371470959},
            {1.9911075627136585, 1.7988370707022954, 2.1628169629781153},
            {-1.2746533540787204, -1.2656932106535808, -1.2960414783359042},
            {2.183552003953887E-06, 1.8123013181597618E-06, 7.627895788767978E-07},
            {0.7615232170681434, 0.7601363517567343, 0.7458141531797433}},
        {0.9572261089148711, 0.9560885100149376, 0.9408001164775538}},
    {{0.0, 0.0, 65504.0},
        {{4.130027794965119, 4.762085915486089, 5.483230754496044},
            {1.9911075627136585, 1.7988370707022954, 2.1628169629781153},
            {-1.2746533540787204, -1.2656932106535808, -1.2960414783359042},
            {2.183552003953887E-06, 1.8123013181597618E-06, 7.627895788767978E-07},
            {0.7615232170681434, 0.7601363517567343, 0.7458141531797433}},
        {0.9572261089148711, 0.9560885100149376, 0.9408001164775538}},
}};

// SpektraLab e6fdcdb7's hdr_family_a and hdr_derive_tables on a synthetic
// medium: the knee, the shoulder's shift, the white, and the gain table with
// its Ks at sample indices, Ks rounded to float as SpektraLab returns it.
struct GainSample
{
    std::size_t index;
    double log2Gain;
    double smoothed;
};

struct FamilyAVector
{
    double headroom;
    double kneeEv;
    double kneeLog2Y;
    double delta;
    double whiteY;
    std::array<GainSample, 17> samples;
};

constexpr std::array<FamilyAVector, 2> kFamilyA{{
    {4, 0.78885821201160422, -1.4896085272002033, 1.5848838095390625, 0.94999369035688574,
        {{{0, 0, 0}, {150, 0, 0}, {170, 0, 0}, {180, 0, 0}, {190, 0, 0}, {200, 0, 0}, {210, 0, 0},
            {220, 0, 8.82675886e-05}, {230, 0.044071400122766446, 0.0632652193},
            {235, 0.23492645510663634, 0.25509724}, {240, 0.56583037340697639, 0.561421812},
            {245, 0.89336635571647971, 0.916804016}, {248, 1.1692001423473242, 1.20459509},
            {250, 1.4076878445174268, 1.43669212}, {252, 1.715071321622629, 1.67074406},
            {254, 1.940974441284254, 1.85303092}, {255, 2, 1.91317475}}}},
    {16, 0.78885821201160422, -1.4896085272002033, 2.902234889790535, 0.94999369035688574,
        {{{0, 0, 0}, {150, 0, 0}, {170, 0, 0}, {180, 0, 0}, {190, 0, 0}, {200, 0, 0}, {210, 0, 0},
            {220, 0, 0.000111077439}, {230, 0.055938738630112006, 0.0809265599},
            {235, 0.30335957342774744, 0.331834137}, {240, 0.75041313343669669, 0.750614583},
            {245, 1.2415242668675324, 1.29690111}, {248, 1.7092504695364414, 1.82998705},
            {250, 2.1770047641245283, 2.34564567}, {252, 2.9353614522162608, 2.95241475},
            {254, 3.7368317003713214, 3.49326921}, {255, 4, 3.68888021}}}}}};

// The chain matches spektrafilm to float rounding: its hanatos2025 table is
// float, and the largest difference measured over 348 inputs is 5e-8.
[[nodiscard]] bool Near(double actual, double expected) noexcept
{
    return std::abs(actual - expected) <= 1e-6 * std::abs(expected) + 1e-7;
}

[[nodiscard]] bool Near(const film::Vec3& actual, const film::Vec3& expected) noexcept
{
    return Near(actual[0], expected[0]) && Near(actual[1], expected[1]) &&
        Near(actual[2], expected[2]);
}

[[nodiscard]] double Luminance(const film::FilmModel& model, const film::Vec3& rgb) noexcept
{
    const auto& matrix = model.gamut.rgbToXyz;
    return matrix[3] * rgb[0] + matrix[4] * rgb[1] + matrix[5] * rgb[2];
}

[[nodiscard]] double Bt2020Luminance(LinearRgb nits) noexcept
{
    return 0.2627 * nits.red + 0.678 * nits.green + 0.0593 * nits.blue;
}

// The oracle's settings: spektrafilm's own with both scanner corrections on.
constexpr SpektrafilmParameters kScanForPrint = [] {
    auto settings = test::kSpektrafilmOwnSettings;
    settings.whiteCorrection = settings.blackCorrection = true;
    return settings;
}();

void TestOracleVectors()
{
    film::FilmModel sdr{};
    film::FilmModel hdr{};
    FO4HDR_CHECK(film::BuildFilmModel(film::OutputGamut::bt709, true, sdr, kScanForPrint));
    FO4HDR_CHECK(film::BuildFilmModel(film::OutputGamut::bt2020, false, hdr, kScanForPrint));
    for (const auto& vector : kOracle)
    {
        film::FilmStages stages{};
        const auto rgb = film::EvaluateFilm(sdr, vector.input, &stages);
        FO4HDR_CHECK(Near(stages.logExposureFilm, vector.sdr.logExposureFilm));
        FO4HDR_CHECK(Near(stages.densityFilm, vector.sdr.densityFilm));
        FO4HDR_CHECK(Near(stages.logExposurePrint, vector.sdr.logExposurePrint));
        FO4HDR_CHECK(Near(stages.densityPrint, vector.sdr.densityPrint));
        FO4HDR_CHECK(Near(stages.rgbOut, vector.sdr.rgbOut));
        FO4HDR_CHECK(rgb == stages.rgbOut);
        FO4HDR_CHECK(Near(film::EvaluateFilm(hdr, vector.input), vector.hdrBase));
    }
}

// The stock with that profile id; one past the last when there is none, which
// fails creation.
template <typename Stock, std::size_t Count>
[[nodiscard]] Stock FindStock(
    const std::array<std::string_view, Count>& ids, std::string_view id) noexcept
{
    return static_cast<Stock>(std::ranges::find(ids, id) - ids.begin());
}

// The oracle case's film, print and control settings.
[[nodiscard]] SpektrafilmParameters OracleParameters(const spektrafilm_oracle::Case& oracleCase) noexcept
{
    const auto& settings = oracleCase.settings;
    return {.film = FindStock<SpektrafilmFilm>(kSpektrafilmFilmIds, oracleCase.film),
        .print = FindStock<SpektrafilmPrint>(kSpektrafilmPrintIds, oracleCase.print),
        .filmExposureEv = settings.filmExposureEv,
        .couplersEnabled = settings.couplersActive,
        .couplersAmount = settings.couplersAmount,
        .sameLayerInhibition = settings.sameLayerInhibition,
        .interLayerInhibition = settings.interLayerInhibition,
        .printAutoCompensation = settings.printAutoCompensation,
        .printExposure = settings.printExposure,
        .printYFilterCc = settings.printYFilterCc,
        .printMFilterCc = settings.printMFilterCc,
        .preflashExposure = settings.preflashExposure,
        .preflashYFilterCc = settings.preflashYFilterCc,
        .preflashMFilterCc = settings.preflashMFilterCc,
        .gammaFactor = settings.gammaFactor,
        .gammaFactorFast = settings.gammaFactorFast,
        .gammaFactorSlow = settings.gammaFactorSlow,
        .gammaFactorRed = settings.gammaFactorRed,
        .gammaFactorGreen = settings.gammaFactorGreen,
        .gammaFactorBlue = settings.gammaFactorBlue,
        .developerExhaustion = settings.developerExhaustion,
        .whiteCorrection = settings.whiteCorrection,
        .whiteLevel = settings.whiteLevel,
        .blackCorrection = settings.blackCorrection,
        .blackLevel = settings.blackLevel};
}

void CheckOracleCase(const spektrafilm_oracle::Case& oracleCase)
{
    const auto parameters = OracleParameters(oracleCase);
    film::FilmModel sdr{};
    film::FilmModel hdr{};
    FO4HDR_CHECK(film::BuildFilmModel(film::OutputGamut::bt709, true, sdr, parameters));
    FO4HDR_CHECK(film::BuildFilmModel(film::OutputGamut::bt2020, false, hdr, parameters));
    for (std::size_t input = 0; input < spektrafilm_oracle::kInputs.size(); ++input)
    {
        const auto& scene = spektrafilm_oracle::kInputs[input];
        const auto& taps = oracleCase.vectors[input].taps;
        film::FilmStages stages{};
        const auto rgb = film::EvaluateFilm(sdr, scene, &stages);
        FO4HDR_CHECK(Near(stages.logExposureFilm, taps[0]));
        FO4HDR_CHECK(Near(stages.densityFilm, taps[1]));
        FO4HDR_CHECK(Near(stages.logExposurePrint, taps[2]));
        FO4HDR_CHECK(Near(stages.densityPrint, taps[3]));
        FO4HDR_CHECK(Near(stages.rgbOut, taps[4]));
        FO4HDR_CHECK(rgb == stages.rgbOut);
        FO4HDR_CHECK(Near(film::EvaluateFilm(hdr, scene), taps[5]));
    }
}

// spektrafilm 3bb2c2d2's pointwise chain on the oracle's 14 inputs: each control
// moved off its default, every film on Portra Endura, every paper under Portra
// 400, and two pairs with every control moved.
void TestControlVectors()
{
    for (const auto& oracleCase : spektrafilm_oracle::kCases) CheckOracleCase(oracleCase);
}

// The generated stocks follow the settings' order.
void TestStockIds()
{
    for (std::size_t index = 0; index < kSpektrafilmFilmCount; ++index)
    {
        const auto* stock = film::FindNegativeStock(static_cast<SpektrafilmFilm>(index));
        FO4HDR_CHECK(stock != nullptr && stock->id == kSpektrafilmFilmIds[index]);
    }
    for (std::size_t index = 0; index < kSpektrafilmPrintCount; ++index)
    {
        const auto* stock = film::FindPrintStock(static_cast<SpektrafilmPrint>(index));
        FO4HDR_CHECK(stock != nullptr && stock->id == kSpektrafilmPrintIds[index]);
    }
}

// Auto Print's paper, as SpektraLab's own self-test lays it out: Fujifilm films
// on Crystal Archive Type II, Portras on Portra Endura, cine films and Verita on
// Vision 2383, Ultramax 400 on Ultra Endura and the other Kodaks on Supra Endura,
// each film but those three on its profile's target print. Auto Print is on by
// default and keeps the default pair.
void TestRecommendedPrints()
{
    constexpr auto crystal = SpektrafilmPrint::fujifilmCrystalArchiveTypeII;
    constexpr auto supra = SpektrafilmPrint::kodakSupraEndura;
    constexpr auto ultra = SpektrafilmPrint::kodakUltraEndura;
    constexpr auto portra = SpektrafilmPrint::kodakPortraEndura;
    constexpr auto vision = SpektrafilmPrint::kodak2383;
    constexpr std::array<SpektrafilmPrint, kSpektrafilmFilmCount> expected{crystal, crystal, crystal,
        supra, supra, ultra, portra, portra, portra, portra, portra, vision, vision, vision, vision, vision};
    for (std::size_t index = 0; index < kSpektrafilmFilmCount; ++index)
    {
        const auto film = static_cast<SpektrafilmFilm>(index);
        const auto* stock = film::FindNegativeStock(film);
        FO4HDR_CHECK(RecommendedSpektrafilmPrint(film) == expected[index]);
        FO4HDR_CHECK(stock != nullptr && (stock->targetPrint == expected[index]) ==
            (expected[index] != supra && expected[index] != ultra));
    }
    const SpektrafilmParameters defaults{};
    FO4HDR_CHECK(defaults.printAuto && RecommendedSpektrafilmPrint(defaults.film) == defaults.print);
    FO4HDR_CHECK(RecommendedSpektrafilmPrint(static_cast<SpektrafilmFilm>(kSpektrafilmFilmCount)) ==
        defaults.print);
}

[[nodiscard]] bool IsFinite(const film::Vec3& rgb) noexcept
{
    return std::ranges::all_of(rgb, [](double channel) { return std::isfinite(channel); });
}

// Every film prints on every paper: finite output in both renditions at their
// profiles' defaults, every input above the black the scanner's correction clips
// to, and the HDR one's white below 1, as its gain curve needs.
void TestStockPairs()
{
    for (std::size_t filmIndex = 0; filmIndex < kSpektrafilmFilmCount; ++filmIndex)
        for (std::size_t printIndex = 0; printIndex < kSpektrafilmPrintCount; ++printIndex)
        {
            const SpektrafilmParameters parameters{.film = static_cast<SpektrafilmFilm>(filmIndex),
                .print = static_cast<SpektrafilmPrint>(printIndex)};
            auto sdrParameters = kDefaultSdrToneMapperParameters.spektrafilm;
            sdrParameters.film = parameters.film;
            sdrParameters.print = parameters.print;
            film::FilmModel sdr{};
            film::FilmModel hdr{};
            FO4HDR_CHECK(film::BuildFilmModel(film::OutputGamut::bt709, true, sdr, sdrParameters));
            FO4HDR_CHECK(film::BuildFilmModel(film::OutputGamut::bt2020, true, hdr, parameters));
            for (const auto& scene : spektrafilm_oracle::kInputs)
            {
                const auto print = film::EvaluateFilm(sdr, scene);
                FO4HDR_CHECK(IsFinite(print) && Luminance(sdr, print) > 0.0);
                const auto rgb = film::EvaluateFilm(hdr, scene);
                const double luminance = Luminance(hdr, rgb);
                FO4HDR_CHECK(IsFinite(rgb) && luminance > 0.0 && luminance < 1.0);
            }
        }
}

// A control's range; a preflash filter is tried with the preflash at its maximum.
struct ControlRange
{
    double SpektrafilmParameters::*field;
    double minimum;
    double maximum;
    bool preflash;
};

constexpr std::array<ControlRange, 19> kControlRanges{{
    {&SpektrafilmParameters::filmExposureEv, -kMaximumSpektrafilmFilmExposureEv,
        kMaximumSpektrafilmFilmExposureEv, false},
    {&SpektrafilmParameters::couplersAmount, 0.0, kMaximumSpektrafilmCouplersAmount, false},
    {&SpektrafilmParameters::sameLayerInhibition, 0.0, kMaximumSpektrafilmSameLayerInhibition, false},
    {&SpektrafilmParameters::interLayerInhibition, 0.0, kMaximumSpektrafilmInterLayerInhibition, false},
    {&SpektrafilmParameters::printExposure, kMinimumSpektrafilmPrintExposure,
        kMaximumSpektrafilmPrintExposure, false},
    {&SpektrafilmParameters::printYFilterCc, -kMaximumSpektrafilmPrintFilterCc,
        kMaximumSpektrafilmPrintFilterCc, false},
    {&SpektrafilmParameters::printMFilterCc, -kMaximumSpektrafilmPrintFilterCc,
        kMaximumSpektrafilmPrintFilterCc, false},
    {&SpektrafilmParameters::preflashExposure, 0.0, kMaximumSpektrafilmPreflashExposure, false},
    {&SpektrafilmParameters::preflashYFilterCc, -kMaximumSpektrafilmPreflashFilterCc,
        kMaximumSpektrafilmPreflashFilterCc, true},
    {&SpektrafilmParameters::preflashMFilterCc, -kMaximumSpektrafilmPreflashFilterCc,
        kMaximumSpektrafilmPreflashFilterCc, true},
    {&SpektrafilmParameters::gammaFactor, kMinimumSpektrafilmGammaFactor,
        kMaximumSpektrafilmGammaFactor, false},
    {&SpektrafilmParameters::gammaFactorFast, kMinimumSpektrafilmGammaFactor,
        kMaximumSpektrafilmFastAndChannelGammaFactor, false},
    {&SpektrafilmParameters::gammaFactorSlow, kMinimumSpektrafilmGammaFactor,
        kMaximumSpektrafilmGammaFactor, false},
    {&SpektrafilmParameters::gammaFactorRed, kMinimumSpektrafilmGammaFactor,
        kMaximumSpektrafilmFastAndChannelGammaFactor, false},
    {&SpektrafilmParameters::gammaFactorGreen, kMinimumSpektrafilmGammaFactor,
        kMaximumSpektrafilmFastAndChannelGammaFactor, false},
    {&SpektrafilmParameters::gammaFactorBlue, kMinimumSpektrafilmGammaFactor,
        kMaximumSpektrafilmFastAndChannelGammaFactor, false},
    {&SpektrafilmParameters::developerExhaustion, 0.0, kMaximumSpektrafilmDeveloperExhaustion, false},
    {&SpektrafilmParameters::whiteLevel, kMinimumSpektrafilmWhiteLevel,
        kMaximumSpektrafilmWhiteLevel, false},
    {&SpektrafilmParameters::blackLevel, 0.0, kMaximumSpektrafilmBlackLevel, false},
}};

void CheckCreation(const SpektrafilmParameters& spektrafilm)
{
    ToneMapperParameters parameters{};
    parameters.spektrafilm = spektrafilm;
    FO4HDR_CHECK(ValidateToneMapperParameters(ProductionToneMapperAlgorithm::spektrafilm, parameters));
    for (const double peak : {kMinimumDisplayPeakNits, kMaximumDisplayPeakNits})
        FO4HDR_CHECK(CreateSpektrafilmTransform(peak, parameters) != nullptr);
    FO4HDR_CHECK(CreateSdrSpektrafilmTransform(parameters) != nullptr);
}

// Both renditions build at each control's ends and with each switch flipped,
// one control at a time on the default pair.
void TestControlRanges()
{
    for (const auto& range : kControlRanges)
        for (const double value : {range.minimum, range.maximum})
        {
            SpektrafilmParameters parameters{};
            parameters.*range.field = value;
            if (range.preflash) parameters.preflashExposure = kMaximumSpektrafilmPreflashExposure;
            CheckCreation(parameters);
        }
    for (const auto field : {&SpektrafilmParameters::couplersEnabled,
             &SpektrafilmParameters::printAutoCompensation, &SpektrafilmParameters::whiteCorrection,
             &SpektrafilmParameters::blackCorrection, &SpektrafilmParameters::hdrHeadroomAuto})
    {
        SpektrafilmParameters parameters{};
        parameters.*field = !(parameters.*field);
        CheckCreation(parameters);
    }
}

// Neutral and colored scenes through the transform at Film Exposure c against
// the base's transform, at Film Exposure b, on the scene scaled by 2^(c - b).
void CheckScaledScene(const SpektrafilmTransform& transform,
    const SpektrafilmTransform& reference, double scale)
{
    for (int stop = -10; stop <= 10; stop += 2)
    {
        const double scene = 0.184 * std::exp2(stop);
        for (const LinearRgb color :
             {LinearRgb{scene, scene, scene}, LinearRgb{scene, 0.5 * scene, 0.2 * scene}})
        {
            const auto mapped = EvaluateSpektrafilmLutNits(transform, color);
            const auto expected = EvaluateSpektrafilmLutNits(
                reference, {scale * color.red, scale * color.green, scale * color.blue});
            FO4HDR_CHECK(Near(mapped.red, expected.red) && Near(mapped.green, expected.green) &&
                Near(mapped.blue, expected.blue));
        }
    }
}

void CheckExposureScalesScene(const ToneMapperParameters& base, double peak)
{
    const auto reference = CreateSpektrafilmTransform(peak, base);
    FO4HDR_CHECK(reference != nullptr);
    for (const double exposure :
         {-kMaximumSpektrafilmFilmExposureEv, kMaximumSpektrafilmFilmExposureEv})
    {
        auto parameters = base;
        parameters.spektrafilm.filmExposureEv = exposure;
        const auto transform = CreateSpektrafilmTransform(peak, parameters);
        FO4HDR_CHECK(transform != nullptr);
        if (reference != nullptr && transform != nullptr)
            CheckScaledScene(
                *transform, *reference, std::exp2(exposure - base.spektrafilm.filmExposureEv));
    }
}

// Without Auto Compensation the print is not re-timed, so Film Exposure only
// scales the scene, and the HDR curve, read on the print's own axis, is the
// same at every Film Exposure. Read on the scene's axis it moved by up to 1.4
// stops, and these pairs had none from +3.75, +2.75 and +2.75 EV.
void TestFilmExposureWithoutCompensation()
{
    constexpr std::array<std::array<std::string_view, 2>, 3> kPairs{{
        {"kodak_portra_400", "kodak_portra_endura"},
        {"kodak_portra_800_push2", "kodak_ultra_endura"},
        {"fujifilm_xtra_400", "kodak_endura_premier"},
    }};
    for (const auto& [film, print] : kPairs)
    {
        ToneMapperParameters base{};
        base.spektrafilm.film = FindStock<SpektrafilmFilm>(kSpektrafilmFilmIds, film);
        base.spektrafilm.print = FindStock<SpektrafilmPrint>(kSpektrafilmPrintIds, print);
        base.spektrafilm.printAutoCompensation = false;
        for (const double peak : {kMinimumDisplayPeakNits, kMaximumDisplayPeakNits})
            CheckExposureScalesScene(base, peak);
    }
}

// spektrafilm's own levels decode to the values it computes, bit for bit.
void TestScannerLevels()
{
    constexpr auto own = test::kSpektrafilmOwnSettings;
    FO4HDR_CHECK(film::DecodeScannerLevel(own.whiteLevel) == film::data::kScannerLevels[0]);
    FO4HDR_CHECK(film::DecodeScannerLevel(own.blackLevel) == film::data::kScannerLevels[1]);
}

// The synthetic medium: mid-grey's gamma 1.28, white 0.95.
void SyntheticRamp(std::vector<double>& ev, std::vector<double>& y)
{
    ev.resize(961);
    y.resize(961);
    for (std::size_t index = 0; index < ev.size(); ++index)
    {
        ev[index] = -12.0 + 0.025 * static_cast<double>(index);
        const double t = 0.25 * std::exp2(1.6 * ev[index]);
        y[index] = 0.95 * t / (t + 1.0);
    }
}

// The table is exactly 0 below the knee, never falls, ends at log2 H, and its
// smoothed copy stays within 0 and log2 H.
void CheckGainInvariants(const film::HdrGainCurve& curve)
{
    const double top = std::log2(curve.headroom);
    for (std::size_t index = 0; index < film::kHdrGainSamples; ++index)
    {
        const double log2Y = -12.0 + 12.0 * static_cast<double>(index) / 255.0;
        if (log2Y < curve.kneeLog2Y) FO4HDR_CHECK(curve.log2Gain[index] == 0.0);
        if (index > 0U) FO4HDR_CHECK(curve.log2Gain[index] >= curve.log2Gain[index - 1U]);
        FO4HDR_CHECK(curve.smoothed[index] >= 0.0 && curve.smoothed[index] <= top);
    }
    FO4HDR_CHECK(curve.log2Gain.back() == top);
}

void TestFamilyA()
{
    std::vector<double> ev;
    std::vector<double> y;
    SyntheticRamp(ev, y);
    for (const auto& vector : kFamilyA)
    {
        film::HdrGainCurve curve{};
        FO4HDR_CHECK(film::BuildHdrGainCurve(ev, y, vector.headroom, curve));
        FO4HDR_CHECK(std::abs(curve.kneeEv - vector.kneeEv) <= 1e-12);
        FO4HDR_CHECK(std::abs(curve.kneeLog2Y - vector.kneeLog2Y) <= 1e-12);
        FO4HDR_CHECK(std::abs(curve.delta - vector.delta) <= 1e-12);
        FO4HDR_CHECK(std::abs(curve.whiteY - vector.whiteY) <= 1e-12);
        for (const auto& sample : vector.samples)
        {
            FO4HDR_CHECK(std::abs(curve.log2Gain[sample.index] - sample.log2Gain) <= 1e-12);
            FO4HDR_CHECK(std::abs(curve.smoothed[sample.index] - sample.smoothed) <= 1e-6);
        }
        CheckGainInvariants(curve);
    }
}

[[nodiscard]] bool GainCurveFails(
    const std::vector<double>& ev, const std::vector<double>& y, double headroom)
{
    film::HdrGainCurve curve{};
    curve.headroom = 2.0;
    const bool built = film::BuildHdrGainCurve(ev, y, headroom, curve);
    return !built && curve.headroom == 0.0;
}

// Every medium family A cannot read fails and clears the curve: no headroom, a
// short or unordered ramp, a white at display white, and no knee.
void TestFamilyAFailures()
{
    std::vector<double> ev;
    std::vector<double> y;
    SyntheticRamp(ev, y);
    FO4HDR_CHECK(GainCurveFails(ev, y, 1.0));
    FO4HDR_CHECK(GainCurveFails(ev, y, std::numeric_limits<double>::quiet_NaN()));
    FO4HDR_CHECK(GainCurveFails(ev, y, std::numeric_limits<double>::infinity()));
    FO4HDR_CHECK(GainCurveFails(ev, {y.begin(), y.end() - 1}, 4.0));
    auto unordered = ev;
    std::swap(unordered[10], unordered[11]);
    FO4HDR_CHECK(GainCurveFails(unordered, y, 4.0));
    auto bright = y;
    for (auto& value : bright) value /= 0.9;
    FO4HDR_CHECK(GainCurveFails(ev, bright, 4.0));
    std::vector<double> straight(ev.size());
    std::ranges::transform(
        ev, straight.begin(), [](double stop) { return 1e-4 * std::exp2(stop / 2.0); });
    FO4HDR_CHECK(GainCurveFails(ev, straight, 4.0));
}

// A print family A cannot read, every coupler control at its end on C200 printed
// on Ultra Endura, keeps its SDR picture at both peak ends, as SpektraLab's app
// shows a print whose curve its engine refuses: no gain, so 203 nits for each unit
// of the print. Its HDR table bakes as startup bakes it.
void TestRefusedCurveKeepsSdrPicture()
{
    ToneMapperParameters parameters{};
    auto& settings = parameters.spektrafilm;
    settings.film = SpektrafilmFilm::fujifilmC200;
    settings.print = SpektrafilmPrint::kodakUltraEndura;
    settings.printAuto = false;
    settings.couplersAmount = kMaximumSpektrafilmCouplersAmount;
    settings.sameLayerInhibition = kMaximumSpektrafilmSameLayerInhibition;
    settings.interLayerInhibition = kMaximumSpektrafilmInterLayerInhibition;
    for (const double peak : {kMinimumDisplayPeakNits, kMaximumDisplayPeakNits})
    {
        const auto transform = CreateSpektrafilmTransform(peak, parameters);
        FO4HDR_CHECK(transform != nullptr);
        if (transform == nullptr) continue;
        for (int stop = -8; stop <= 8; stop += 2)
        {
            const double scene = 0.184 * std::exp2(stop);
            const LinearRgb neutral{scene, scene, scene};
            const auto print = EvaluateSpektrafilmPrint(*transform, neutral);
            const auto nits = EvaluateSpektrafilmLutNits(*transform, neutral);
            FO4HDR_CHECK(nits.red == kSceneReferenceWhiteNits * print.red &&
                nits.green == kSceneReferenceWhiteNits * print.green &&
                nits.blue == kSceneReferenceWhiteNits * print.blue);
        }
    }
    FO4HDR_CHECK(BuildOperatorLut(ProductionToneMapperAlgorithm::spektrafilm, 1000.0, parameters,
        {.threads = OperatorLutBakeThreadCount()}).IsValid());
}

// At spektrafilm's own settings, scanned for print, HDR keeps the print below the
// knee, mid-grey at 203 times the print's 0.178, and expands the rest at
// SpektraLab's default headroom. Neutrals rise as spektrafilm's own do, which dip
// by up to 0.4% in the paper's toe, near -8.5 EV, and by 1e-10 at its white.
void TestHdrRendition()
{
    film::FilmModel base{};
    FO4HDR_CHECK(film::BuildFilmModel(film::OutputGamut::bt2020, true, base, kScanForPrint));
    const auto grey = film::EvaluateFilm(base, {0.184, 0.184, 0.184});
    FO4HDR_CHECK(std::abs(Luminance(base, grey) - 0.1778) <= 1e-4);
    ToneMapperParameters parameters{};
    parameters.spektrafilm = kScanForPrint;
    for (const double peak : {kMinimumDisplayPeakNits, 430.0, 1000.0, kMaximumDisplayPeakNits})
    {
        const auto transform = CreateSpektrafilmTransform(peak, parameters);
        FO4HDR_CHECK(transform != nullptr);
        if (transform == nullptr) continue;
        const auto mapped = EvaluateSpektrafilmLutNits(*transform, {0.184, 0.184, 0.184});
        FO4HDR_CHECK(mapped.red == kSceneReferenceWhiteNits * grey[0]);
        FO4HDR_CHECK(mapped.green == kSceneReferenceWhiteNits * grey[1]);
        FO4HDR_CHECK(mapped.blue == kSceneReferenceWhiteNits * grey[2]);
        double previous = 0.0;
        for (int stop = -24; stop <= 16; ++stop)
        {
            const double scene = std::ldexp(1.0, stop);
            const auto neutral = EvaluateSpektrafilmLutNits(*transform, {scene, scene, scene});
            FO4HDR_CHECK(Bt2020Luminance(neutral) >= 0.995 * previous);
            previous = Bt2020Luminance(neutral);
        }
    }
}

// The gain's stops over a neutral's print.
[[nodiscard]] double GainStops(const SpektrafilmTransform& transform, double scene) noexcept
{
    const LinearRgb neutral{scene, scene, scene};
    const double print = Bt2020Luminance(EvaluateSpektrafilmPrint(transform, neutral));
    return std::log2(Bt2020Luminance(EvaluateSpektrafilmLutNits(transform, neutral)) /
        (kSceneReferenceWhiteNits * print));
}

// SpektraLab's screen weight: a display log2(peak / 203) stops over SDR white
// shows that share of the gain's stops, all of them from HDR Headroom's stops,
// which cap them.
[[nodiscard]] double DisplayShare(double peak, double headroomEv) noexcept
{
    return std::min(1.0, std::log2(peak / kSceneReferenceWhiteNits) / headroomEv);
}

void CheckDisplayShare(double headroomEv)
{
    ToneMapperParameters parameters{};
    parameters.spektrafilm.hdrHeadroomEv = headroomEv;
    const std::array transforms{CreateSpektrafilmTransform(kMaximumDisplayPeakNits, parameters),
        CreateSpektrafilmTransform(kMinimumDisplayPeakNits, parameters)};
    const bool built = std::ranges::none_of(transforms, [](const auto& transform) { return !transform; });
    FO4HDR_CHECK(built);
    if (!built) return;
    const auto& [top, low] = transforms;
    const double topShare = DisplayShare(kMaximumDisplayPeakNits, headroomEv);
    const double lowShare = DisplayShare(kMinimumDisplayPeakNits, headroomEv);
    for (int stop = -4; stop <= 12; ++stop)
    {
        const double scene = 0.184 * std::exp2(stop);
        const double stops = GainStops(*top, scene);
        FO4HDR_CHECK(std::abs(GainStops(*low, scene) - lowShare / topShare * stops) <= 1e-12);
        FO4HDR_CHECK(stops >= -1e-12 && stops <= topShare * headroomEv + 1e-12);
    }
}

// Two transforms render every neutral alike, bit for bit.
void CheckSameRendition(const SpektrafilmTransform& first, const SpektrafilmTransform& second)
{
    for (int stop = -4; stop <= 12; ++stop)
    {
        const double scene = 0.184 * std::exp2(stop);
        FO4HDR_CHECK(GainStops(first, scene) == GainStops(second, scene));
    }
}

// At HDR Headroom's ends and default; at the default 2 stops, with Auto HDR
// Headroom off by default, every display from 812 nits, 4 times SDR white,
// renders alike.
void TestDisplayShare()
{
    const double defaultEv = SpektrafilmParameters{}.hdrHeadroomEv;
    for (const double headroomEv :
         {kMinimumSpektrafilmHdrHeadroomEv, defaultEv, kMaximumSpektrafilmHdrHeadroomEv})
        CheckDisplayShare(headroomEv);
    FO4HDR_CHECK(!SpektrafilmParameters{}.hdrHeadroomAuto);
    const std::array transforms{CreateSpektrafilmTransform(4.0 * kSceneReferenceWhiteNits),
        CreateSpektrafilmTransform(kMaximumDisplayPeakNits)};
    const bool built = std::ranges::none_of(transforms, [](const auto& transform) { return !transform; });
    FO4HDR_CHECK(defaultEv == 2.0);
    FO4HDR_CHECK(built);
    if (built) CheckSameRendition(*transforms[0], *transforms[1]);
}

// Auto HDR Headroom takes the display's own headroom, log2(peak / 203) stops
// within HDR Headroom's range, which the display shows in full: the rendition
// is the manual setting's at that value, bit for bit.
void TestAutoHdrHeadroom()
{
    ToneMapperParameters automatic{};
    automatic.spektrafilm.hdrHeadroomAuto = true;
    for (const double peak : {kMinimumDisplayPeakNits, 1000.0, kMaximumDisplayPeakNits})
    {
        ToneMapperParameters manual{};
        manual.spektrafilm.hdrHeadroomEv = std::clamp(std::log2(peak / kSceneReferenceWhiteNits),
            kMinimumSpektrafilmHdrHeadroomEv, kMaximumSpektrafilmHdrHeadroomEv);
        FO4HDR_CHECK(SpektrafilmHdrHeadroomEv(automatic.spektrafilm, peak) == manual.spektrafilm.hdrHeadroomEv);
        const std::array transforms{
            CreateSpektrafilmTransform(peak, automatic), CreateSpektrafilmTransform(peak, manual)};
        const bool built = std::ranges::none_of(transforms, [](const auto& transform) { return !transform; });
        FO4HDR_CHECK(built);
        if (built) CheckSameRendition(*transforms[0], *transforms[1]);
    }
}

// Before the display clamp every channel stays finite and nonnegative: at most
// 1% over the HDR rendition's white, measured 0.15% for bright cyan and up to
// 0.6% for orange at the smallest headrooms, and at most the SDR white, where
// the corrected scan holds the print's paper at 0.76.
void CheckChannels(const SpektrafilmTransform& transform, double limit)
{
    for (int stop = -24; stop <= 16; ++stop)
    {
        const double scene = std::ldexp(1.0, stop);
        for (const LinearRgb color : {LinearRgb{scene, 0.0, 0.0}, LinearRgb{0.0, scene, 0.0},
                 LinearRgb{0.0, 0.0, scene}, LinearRgb{scene, scene * 0.5, 0.0},
                 LinearRgb{0.0, scene, scene * 0.6}, LinearRgb{scene, 0.0, scene}})
        {
            const auto mapped = EvaluateSpektrafilmLutNits(transform, color);
            for (const double channel : {mapped.red, mapped.green, mapped.blue})
                FO4HDR_CHECK(std::isfinite(channel) && channel >= 0.0 && channel <= limit);
        }
    }
}

void TestRanges()
{
    for (const double peak : {kMinimumDisplayPeakNits, kMaximumDisplayPeakNits})
    {
        const auto transform = CreateSpektrafilmTransform(peak);
        FO4HDR_CHECK(transform != nullptr);
        if (transform == nullptr) continue;
        const auto white = EvaluateSpektrafilmLutNits(*transform, {65504.0, 65504.0, 65504.0});
        FO4HDR_CHECK(Bt2020Luminance(white) < peak);
        CheckChannels(*transform, 1.01 * Bt2020Luminance(white));
    }
    const auto sdr = CreateSdrSpektrafilmTransform();
    FO4HDR_CHECK(sdr != nullptr);
    if (sdr == nullptr) return;
    CheckChannels(*sdr, kSpektrafilmSdrPeakNits);
    const auto white = EvaluateSpektrafilmLutNits(*sdr, {65504.0, 65504.0, 65504.0});
    FO4HDR_CHECK(white.green > 75.0 && white.green < 77.0);
    film::FilmModel model{};
    FO4HDR_CHECK(film::BuildFilmModel(
        film::OutputGamut::bt709, true, model, kDefaultSdrToneMapperParameters.spektrafilm));
    const auto print = film::EvaluateFilm(model, {0.184, 0.184, 0.184});
    const auto grey = EvaluateSpektrafilmLutNits(*sdr, {0.184, 0.184, 0.184});
    FO4HDR_CHECK(grey.green == kSpektrafilmSdrPeakNits * print[1]);
}

// The LUT's input contract: NaN and negatives are black, and values over the
// FP16 maximum are that maximum. The black is the paper's, lifted.
void TestInputs()
{
    for (const auto& transform :
         {CreateSpektrafilmTransform(1000.0), CreateSdrSpektrafilmTransform()})
    {
        FO4HDR_CHECK(transform != nullptr);
        if (transform == nullptr) continue;
        const auto black = EvaluateSpektrafilmLutNits(*transform, {});
        const auto sanitized = EvaluateSpektrafilmLutNits(*transform,
            {std::numeric_limits<double>::quiet_NaN(), -1.0, -0.0});
        FO4HDR_CHECK(black.green > 0.0);
        FO4HDR_CHECK(sanitized.red == black.red);
        FO4HDR_CHECK(sanitized.green == black.green);
        FO4HDR_CHECK(sanitized.blue == black.blue);
        const auto top = EvaluateSpektrafilmLutNits(*transform, {1e30, 1e30, 1e30});
        const auto endpoint = EvaluateSpektrafilmLutNits(*transform, {65504.0, 65504.0, 65504.0});
        FO4HDR_CHECK(top.green == endpoint.green);
    }
}

void TestPeaks()
{
    for (const double peak : {std::numeric_limits<double>::quiet_NaN(), 399.0, 2001.0,
             std::numeric_limits<double>::infinity()})
        FO4HDR_CHECK(CreateSpektrafilmTransform(peak) == nullptr);
}

// A film or paper outside the compiled stocks fails creation.
void TestStocks()
{
    ToneMapperParameters unknownFilm{};
    unknownFilm.spektrafilm.film = static_cast<SpektrafilmFilm>(kSpektrafilmFilmCount);
    ToneMapperParameters unknownPrint{};
    unknownPrint.spektrafilm.print = static_cast<SpektrafilmPrint>(kSpektrafilmPrintCount);
    for (const auto& parameters : {unknownFilm, unknownPrint})
    {
        FO4HDR_CHECK(CreateSpektrafilmTransform(1000.0, parameters) == nullptr);
        FO4HDR_CHECK(CreateSdrSpektrafilmTransform(parameters) == nullptr);
        film::FilmModel model;
        FO4HDR_CHECK(!film::BuildFilmModel(
            film::OutputGamut::bt709, true, model, parameters.spektrafilm));
    }
}

// Both tables bake at their edges with only spektrafilm's settings in their
// key, and their black keeps the paper's lifted black by turning off the
// shader's black endpoint.
void TestOperatorTables()
{
    constexpr auto spektrafilm = ProductionToneMapperAlgorithm::spektrafilm;
    ToneMapperParameters parameters{};
    parameters.gt7ColorBlend = kMinimumGt7ColorBlend;
    parameters.spektrafilm.filmExposureEv = 1.5;
    ToneMapperParameters key{};
    key.spektrafilm = parameters.spektrafilm;
    const auto hdr = BuildOperatorLut(spektrafilm, 1000.0, parameters);
    const auto sdr = BuildSdrOperatorLut(spektrafilm, parameters);
    FO4HDR_CHECK(hdr.IsValid());
    FO4HDR_CHECK(sdr.IsValid());
    FO4HDR_CHECK(hdr.edge == kSpektrafilmOperatorLutEdge);
    FO4HDR_CHECK(sdr.edge == kSdrSpektrafilmOperatorLutEdge);
    FO4HDR_CHECK(hdr.toneMapperParameters == key);
    FO4HDR_CHECK(ActiveToneMapperParameters(spektrafilm, parameters) == key);
    FO4HDR_CHECK(sdr.displayPeakNits == kSpektrafilmSdrPeakNits);
    FO4HDR_CHECK(SdrOperatorWhiteNits(spektrafilm) == kSpektrafilmSdrPeakNits);
    FO4HDR_CHECK(OperatorLutInputOffset(spektrafilm) == 1.0 / 65536.0);
    FO4HDR_CHECK(hdr.rgba16.size() > 3U && hdr.rgba16[3] == 0U);
    FO4HDR_CHECK(sdr.rgba16.size() > 3U && sdr.rgba16[3] == 0U);
    const auto contained = ContainSdrOperatorOutput(spektrafilm, {1.2, 0.5, -0.1});
    FO4HDR_CHECK(contained.red == 1.0);
    FO4HDR_CHECK(contained.green == 0.5);
    FO4HDR_CHECK(contained.blue == 0.0);
}

// Each film and print renders with its own measured edges, and a pair outside
// the table with none; the other operators keep their looks' edges.
void TestPairEdges()
{
    constexpr auto spektrafilm = ProductionToneMapperAlgorithm::spektrafilm;
    ToneMapperParameters parameters{};
    for (std::size_t film = 0; film < kSpektrafilmFilmCount; ++film)
        for (std::size_t print = 0; print < kSpektrafilmPrintCount; ++print)
        {
            parameters.spektrafilm.film = static_cast<SpektrafilmFilm>(film);
            parameters.spektrafilm.print = static_cast<SpektrafilmPrint>(print);
            const auto& edges = kSpektrafilmPairOperatorLutEdges[film][print];
            FO4HDR_CHECK(QualifiedOperatorLutEdge(spektrafilm, OperatorLutTarget::hdr10, parameters) == edges[0]);
            FO4HDR_CHECK(QualifiedOperatorLutEdge(spektrafilm, OperatorLutTarget::sdr, parameters) == edges[1]);
        }
    FO4HDR_CHECK(QualifiedOperatorLutEdge(spektrafilm, OperatorLutTarget::hdr10, ToneMapperParameters{}) ==
        kSpektrafilmOperatorLutEdge);
    parameters.spektrafilm.print = static_cast<SpektrafilmPrint>(kSpektrafilmPrintCount);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(spektrafilm, OperatorLutTarget::hdr10, parameters) == 0U);
    parameters.spektrafilm = {};
    parameters.spektrafilm.film = static_cast<SpektrafilmFilm>(kSpektrafilmFilmCount);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(spektrafilm, OperatorLutTarget::sdr, parameters) == 0U);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(ProductionToneMapperAlgorithm::gt7, OperatorLutTarget::hdr10, parameters) ==
        kGt7OperatorLutEdge);
}

}  // namespace

void RunSpektrafilmTests()
{
    TestOracleVectors();
    TestControlVectors();
    TestStockIds();
    TestRecommendedPrints();
    TestStockPairs();
    TestControlRanges();
    TestFilmExposureWithoutCompensation();
    TestScannerLevels();
    TestFamilyA();
    TestFamilyAFailures();
    TestRefusedCurveKeepsSdrPicture();
    TestHdrRendition();
    TestDisplayShare();
    TestAutoHdrHeadroom();
    TestRanges();
    TestInputs();
    TestPeaks();
    TestStocks();
    TestOperatorTables();
    TestPairEdges();
}

}  // namespace fo4hdr::tests

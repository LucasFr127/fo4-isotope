// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/OpenDrt.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace fo4hdr::tests {
namespace {

struct UpstreamVector
{
    LinearRgb input;
    LinearRgb output;
};

// The pinned OpenDRT.dctl compiled as C++ float, preset mode with the Standard
// look and linear Rec.709 input, returning just before its clamp and display
// encoding. Outputs are nits: PQ's 1 is 10000 nits, the sRGB preset's 1 is 100.
constexpr std::array<UpstreamVector, 12> kHdr1000{{
    {{0, 0, 0}, {0.00505366302, 0.00505366188, 0.00505366131}},
    {{0.00999999978, 0.00999999978, 0.00999999978}, {0.117461714, 0.117461677, 0.117461677}},
    {{0.180000007, 0.180000007, 0.180000007}, {14.3185048, 14.3185048, 14.3185013}},
    {{1, 1, 1}, {147.738568, 147.738568, 147.73855}},
    {{16, 16, 16}, {813.021511, 813.021511, 813.021436}},
    {{1000, 1000, 1000}, {1001.61709, 1001.61709, 1001.61701}},
    {{0.180000007, 0.0199999996, 0.00999999978}, {4.82018309, 0.870356671, 0.261260575}},
    {{0.0199999996, 0.150000006, 0.0299999993}, {2.95046542, 7.08749052, 1.76942442}},
    {{0.00999999978, 0.0299999993, 0.25}, {1.34752729, 1.48010527, 13.9214704}},
    {{2.5, 1.20000005, 0.300000012}, {262.274928, 202.878583, 81.50056}},
    {{0.400000006, 0.899999976, 3}, {122.743556, 174.631365, 347.099192}},
    {{40, 6, 1}, {880.127624, 699.44717, 383.771174}}}};
constexpr std::array<UpstreamVector, 6> kHdrPeaks{{
    {{0.180000007, 0.180000007, 0.180000007}, {12.060455, 12.0604527, 12.0604527}},
    {{2.5, 1.20000005, 0.300000012}, {139.081823, 116.512328, 54.2557612}},
    {{40, 6, 1}, {288.689714, 253.436845, 178.441927}},
    {{0.180000007, 0.180000007, 0.180000007}, {16.9185025, 16.918499, 16.9184979}},
    {{2.5, 1.20000005, 0.300000012}, {429.09015, 319.422185, 122.657334}},
    {{40, 6, 1}, {2833.96751, 1967.20466, 795.162842}}}};
constexpr std::array<UpstreamVector, 8> kSdr{{
    {{0, 0, 0}, {0.018127868, 0.0181278694, 0.0181278694}},
    {{0.00999999978, 0.00999999978, 0.00999999978}, {0.249827118, 0.249827094, 0.249827094}},
    {{0.180000007, 0.180000007, 0.180000007}, {12.3731948, 12.3731829, 12.3731859}},
    {{16, 16, 16}, {95.7080066, 95.7080126, 95.7080126}},
    {{0.180000007, 0.0199999996, 0.00999999978}, {8.83599296, 0.558489282, 0.231534871}},
    {{0.00999999978, 0.0299999993, 0.25}, {0.346842315, 1.80594344, 15.08324}},
    {{2.5, 1.20000005, 0.300000012}, {80.7752609, 60.8014464, 27.0541847}},
    {{40, 6, 1}, {111.104393, 89.9849355, 63.9648438}}}};

// Upstream's Standard values, which the vectors here are computed at; the
// project's defaults differ.
constexpr OpenDrtLookParameters kUpstreamStandard{10.0, 1.66, 0.003, 0.5};

// The standard look with these settings.
[[nodiscard]] constexpr ToneMapperParameters StandardSettings(const OpenDrtLookParameters& settings) noexcept
{
    ToneMapperParameters parameters{};
    parameters.openDrtMiddleGrayNits = settings.middleGrayNits;
    parameters.openDrtContrast = settings.contrast;
    parameters.openDrtShadowToe = settings.shadowToe;
    parameters.openDrtHdrPurity = settings.hdrPurity;
    return parameters;
}

// The same source with Display Grey Luminance and HDR Purity set and the look's
// Contrast and Toe replaced after its presets, as stickshift mode sets them. A
// zero peak is the sRGB Display preset.
struct SliderCase
{
    double peak;
    ToneMapperParameters parameters;
    std::array<UpstreamVector, 6> vectors;
};
constexpr std::array<SliderCase, 4> kSliderCases{{
    {1000.0, StandardSettings({25.0, 1.25, 0.05, 1.0}), {{
        {{0, 0, 0}, {0.0429727515, 0.042972747, 0.0429727424}},
        {{0.180000007, 0.180000007, 0.180000007}, {35.7962702, 35.7962586, 35.7962539}},
        {{16, 16, 16}, {849.50313, 849.50313, 849.503055}},
        {{0.180000007, 0.0199999996, 0.00999999978}, {15.0094577, 3.38442129, 1.36031973}},
        {{2.5, 1.20000005, 0.300000012}, {378.024764, 292.368326, 118.226679}},
        {{40, 6, 1}, {943.8546, 726.85793, 368.886627}}}}},
    {4000.0, StandardSettings({3.0, 2.0, 0.0, 0.0}), {{
        {{0, 0, 0}, {0.00397707481, 0.00397707481, 0.00397707453}},
        {{0.180000007, 0.180000007, 0.180000007}, {5.07555204, 5.07555145, 5.07554971}},
        {{16, 16, 16}, {2337.83901, 2337.83916, 2337.83886}},
        {{0.180000007, 0.0199999996, 0.00999999978}, {1.27065359, 0.211882616, 0.0558946977}},
        {{2.5, 1.20000005, 0.300000012}, {226.847511, 172.390528, 67.2916789}},
        {{40, 6, 1}, {2258.26994, 1858.21414, 1115.63236}}}}},
    {0.0, StandardSettings({16.0, 1.25, 0.0, 0.5}), {{
        {{0, 0, 0}, {0.416401541, 0.416401448, 0.416401494}},
        {{0.180000007, 0.180000007, 0.180000007}, {18.9107999, 18.910794, 18.9107955}},
        {{16, 16, 16}, {96.3479042, 96.3479102, 96.3479102}},
        {{0.180000007, 0.0199999996, 0.00999999978}, {18.1903929, 1.54728349, 0.705156848}},
        {{2.5, 1.20000005, 0.300000012}, {84.9540532, 66.9410884, 33.0310553}},
        {{40, 6, 1}, {110.556889, 91.7336643, 67.8978086}}}}},
    {0.0, StandardSettings({4.0, 2.0, 0.1, 0.5}), {{
        {{0, 0, 0}, {7.45468355e-05, 7.45468412e-05, 7.45468412e-05}},
        {{0.180000007, 0.180000007, 0.180000007}, {5.66869639, 5.66869602, 5.66869639}},
        {{16, 16, 16}, {95.0488269, 95.0488329, 95.0488329}},
        {{0.180000007, 0.0199999996, 0.00999999978}, {1.39064854, 0.0684350438, 0.0254290935}},
        {{2.5, 1.20000005, 0.300000012}, {78.8828909, 52.7109087, 18.973361}},
        {{40, 6, 1}, {114.820409, 85.8945549, 53.4486234}}}}}}};

// The same source in preset mode with each other look, for the inputs above in
// their order: the look's preset values at 1000 nits, at 300 then 4000 nits and
// in the sRGB Display preset; then at 4000 nits with Middle Gray 20, Contrast 1.25,
// Toe 0.05 and Purity 1, and in the sRGB preset with Middle Gray 5, Contrast 2
// and Toe 0, Contrast and Toe set as stickshift mode sets them.
struct LookVectors
{
    OpenDrtLook look;
    std::array<LinearRgb, kHdr1000.size()> hdr1000;
    std::array<LinearRgb, kHdrPeaks.size()> hdrPeaks;
    std::array<LinearRgb, kSdr.size()> sdr;
    std::array<LinearRgb, 6> hdrSliders;
    std::array<LinearRgb, 6> sdrSliders;
};
constexpr std::array<LookVectors, kOpenDrtLookCount - 1> kLookVectors{{
    {OpenDrtLook::arriba,
        {{{0.0133257913, 0.0133257913, 0.013325789}, {0.0767779693, 0.0767779602, 0.0767779693},
            {14.3185037, 14.3185025, 14.3185002}, {104.25033, 104.25033, 104.250321},
            {679.949969, 679.950044, 679.949969}, {997.763649, 997.763649, 997.7635},
            {4.68831335, 0.734419446, 0.145261802}, {2.83340982, 7.42051518, 1.48396153},
            {1.17622083, 1.33019945, 14.7478352}, {181.594081, 140.353413, 57.6944044},
            {84.9508587, 115.044676, 238.610338}, {739.955828, 559.945032, 279.311333}}},
        {{{12.0604469, 12.0604457, 12.0604457}, {119.017093, 99.1523918, 45.5530453},
            {272.899773, 239.806883, 172.004215}, {16.9185037, 16.9185014, 16.918499},
            {239.183493, 176.071785, 67.0801848}, {1714.89656, 1029.04074, 339.425653}}},
        {{{0.0300729444, 0.0300729327, 0.0300729356}, {0.143759395, 0.143759372, 0.143759383},
            {12.6763195, 12.6763135, 12.6763135}, {94.8898017, 94.8898077, 94.8898077},
            {8.18622261, 0.503154332, 0.163586682}, {0.280329841, 1.90264713, 15.5427963},
            {80.130589, 59.610045, 25.8620381}, {110.702109, 89.9602413, 65.3108537}}},
        {{{0.0183204816, 0.0183204793, 0.0183204793}, {33.837019, 33.8370143, 33.837019},
            {2494.97294, 2494.9728, 2494.97265}, {11.2998975, 1.90614679, 0.431689041},
            {502.61151, 384.050012, 166.355725}, {2852.49084, 1838.0484, 659.005642}}},
        {{{0.00900967789, 0.00900968153, 0.0090096808}, {6.57130107, 6.57130182, 6.57130182},
            {94.1014051, 94.1014111, 94.1014111}, {3.2368768, 0.0941703562, 0.0205408927},
            {69.6712017, 51.629281, 22.2170591}, {107.453954, 89.4409776, 67.4382985}}}},
    {OpenDrtLook::sylvan,
        {{{0.0153421888, 0.0153421877, 0.0153421865}, {0.113425658, 0.11342564, 0.113425631},
            {14.3185095, 14.3185118, 14.3185107}, {153.348232, 153.348232, 153.348204},
            {815.110877, 815.110803, 815.110803}, {1001.72557, 1001.72557, 1001.72549},
            {4.76801186, 0.923248663, 0.375706877}, {2.91196571, 6.36893965, 1.69194289},
            {1.45333222, 1.77033231, 14.0464155}, {276.629124, 218.843687, 78.2807823},
            {133.510716, 186.408702, 352.900513}, {845.009163, 723.028928, 457.743667}}},
        {{{12.060455, 12.0604539, 12.0604504}, {142.316632, 123.874592, 56.0647622},
            {279.645249, 257.979948, 205.225162}, {16.9185107, 16.918506, 16.9185048},
            {461.423546, 339.255817, 119.480221}, {2697.09289, 2064.6359, 904.104933}}},
        {{{0.0454049121, 0.045404915, 0.045404915}, {0.247759093, 0.247759023, 0.247759093},
            {12.4411218, 12.4411225, 12.4411225}, {95.9661067, 95.9661126, 95.9661126},
            {8.590547, 0.728683826, 0.320483581}, {0.414268207, 2.15098038, 14.8429036},
            {78.5168231, 62.800163, 27.853784}, {104.968214, 92.1083629, 74.3162036}}},
        {{{0.131472525, 0.131472516, 0.131472498}, {33.837019, 33.8370237, 33.8370237},
            {2529.89471, 2529.89471, 2529.89441}, {14.0668824, 2.95361999, 1.35265858},
            {555.416159, 400.520228, 147.962421}, {2765.60754, 1845.58675, 494.328216}}},
        {{{0.0401540572, 0.040154063, 0.040154063}, {6.57130182, 6.57130256, 6.57130256},
            {94.3314672, 94.3314731, 94.3314731}, {3.92162912, 0.2551927, 0.127426942},
            {69.433099, 51.1385977, 18.1177512}, {104.70916, 88.6247814, 67.1112359}}}},
    {OpenDrtLook::colorful,
        {{{0.00187912875, 0.00187912832, 0.00187912832}, {0.0951644506, 0.0951644415, 0.0951644233},
            {14.3185072, 14.3185013, 14.3185002}, {141.610447, 141.610438, 141.610429},
            {796.509087, 796.509162, 796.509013}, {1001.54653, 1001.54653, 1001.54646},
            {4.96847264, 0.693803377, 0.136050094}, {2.66258226, 6.96336501, 1.28879678},
            {1.07812652, 1.09122848, 15.0597491}, {257.281587, 188.32881, 67.1001105},
            {105.183637, 154.271908, 354.494937}, {870.631188, 699.615553, 431.141816}}},
        {{{12.0604516, 12.0604481, 12.0604492}, {142.27462, 113.729257, 44.2937249},
            {282.271113, 256.988294, 211.030561}, {16.9185014, 16.9185014, 16.9185002},
            {403.008461, 279.483944, 97.4688586}, {2807.18267, 1877.49445, 698.867589}}},
        {{{0.00688253058, 0.0068825284, 0.00688252985}, {0.194577675, 0.194577652, 0.194577686},
            {12.3738438, 12.373849, 12.3738475}, {95.7330763, 95.7330823, 95.7330823},
            {8.97408351, 0.312392763, 0.0928193855}, {0.123585621, 1.34527907, 15.9333318},
            {85.3593826, 59.9104464, 21.7288435}, {106.22704, 92.1409547, 77.4235606}}},
        {{{0.00619011757, 0.00619011701, 0.00619011587}, {33.837012, 33.8370027, 33.8370027},
            {2562.73478, 2562.73478, 2562.73478}, {11.9958702, 1.88310296, 0.46623969},
            {563.174374, 393.406451, 145.173762}, {3078.79776, 1814.90645, 471.134335}}},
        {{{0.00403224767, 0.00403224694, 0.00403224731}, {6.57107681, 6.57107532, 6.57107607},
            {94.510138, 94.510144, 94.510144}, {3.433837, 0.0850756653, 0.0249549339},
            {77.2903323, 49.968183, 14.9781689}, {107.073319, 89.3988669, 71.4772046}}}},
    {OpenDrtLook::aery,
        {{{0.0236535402, 0.0236953883, 0.0238318398}, {0.194054392, 0.194656241, 0.196618275},
            {13.6357371, 13.8049049, 14.3564516}, {116.154458, 119.311195, 129.603045},
            {636.802763, 661.595762, 742.427111}, {844.585001, 878.550783, 989.288017},
            {5.63043577, 1.12031397, 0.420818105}, {3.29200295, 8.06194614, 1.63968536},
            {1.14695293, 1.48228442, 15.2874494}, {214.757379, 162.841864, 59.6992718},
            {94.2854956, 138.048884, 299.776047}, {700.344592, 615.279637, 477.222316}}},
        {{{11.4848267, 11.6273144, 12.0918581}, {123.278005, 106.686503, 51.8949656},
            {240.392834, 234.64106, 229.813736}, {16.1120342, 16.3119321, 16.9636391},
            {307.335276, 213.744473, 79.7072984}, {1953.14199, 1370.26623, 605.835952}}},
        {{{0.0511804014, 0.0514203217, 0.0518493529}, {0.325658964, 0.328205968, 0.332760508},
            {11.7286429, 12.0554812, 12.6399577}, {77.6281118, 83.8965833, 95.1061964},
            {9.21100751, 0.761085469, 0.284751039}, {0.0649164547, 1.95909012, 15.6328678},
            {71.2242126, 57.0958853, 28.2265306}, {86.1539066, 84.2027485, 84.6628487}}},
        {{{0.0432841534, 0.0433860578, 0.0437182825}, {31.5638119, 32.1202702, 33.9344935},
            {2319.19736, 2411.13514, 2710.87497}, {12.834993, 2.70385353, 1.15698516},
            {610.975064, 433.850102, 172.921829}, {2667.74148, 1964.9528, 987.825245}}},
        {{{0.0172429616, 0.0172605403, 0.0172919696}, {6.24209046, 6.36815876, 6.59359917},
            {77.188158, 83.4298551, 94.5916414}, {3.67521197, 0.230415049, 0.0988033717},
            {65.8950567, 51.9907534, 24.6160537}, {85.2190018, 83.658421, 84.5728278}}}},
    {OpenDrtLook::dystopic,
        {{{0.00253084124, 0.00252943181, 0.00252546698}, {0.0307419646, 0.0307092091, 0.0306170568},
            {14.2663484, 14.1496863, 13.8214836}, {198.199488, 194.408298, 183.742121},
            {845.26062, 824.188739, 764.903724}, {989.559963, 964.385718, 893.559083},
            {2.46362237, 0.408167434, 0.208867204}, {2.07982244, 3.71630042, 1.20584096},
            {0.742527409, 1.09786633, 10.6611883}, {316.071622, 246.071368, 92.1343639},
            {137.372147, 231.412575, 378.796011}, {772.043765, 671.396181, 432.885587}}},
        {{{12.0163069, 11.918043, 11.6416032}, {153.156081, 135.177113, 69.5343316},
            {261.010304, 241.930149, 189.760346}, {16.8570341, 16.7191913, 16.3313851},
            {556.47023, 383.136272, 126.375444}, {2341.83103, 1832.17838, 870.988667}}},
        {{{0.00941098042, 0.00939637684, 0.0093736191}, {0.0824552437, 0.0822246249, 0.0818651868},
            {12.4493599, 12.2289971, 11.8855894}, {97.0955193, 92.4274445, 85.1528108},
            {5.16721718, 0.312589202, 0.182572927}, {0.00221663995, 1.77133307, 12.2690089},
            {81.8566442, 66.9304848, 34.042877}, {99.5334029, 87.5670552, 69.0733135}}},
        {{{0.0328237707, 0.032775722, 0.0326405461}, {33.6558674, 33.2678715, 32.176259},
            {2756.30832, 2687.0811, 2492.31547}, {8.00379901, 1.46644132, 0.83271756},
            {662.150383, 427.20098, 141.691966}, {2478.72263, 1677.12122, 535.873473}}},
        {{{0.0139455486, 0.0139371099, 0.0139239608}, {6.57542497, 6.49011806, 6.35718405},
            {95.9104002, 91.3286328, 84.1884673}, {2.27825604, 0.102768012, 0.0815261854},
            {73.9073277, 56.3956499, 24.2729872}, {98.7550378, 84.4807804, 63.1649554}}}},
    {OpenDrtLook::umbra,
        {{{0.036097515, 0.0359901401, 0.0357475324}, {0.137890584, 0.137243378, 0.135781047},
            {14.1540088, 13.7013767, 12.6786821}, {198.998563, 184.525214, 151.823312},
            {826.336518, 749.045163, 574.408025}, {958.672315, 867.263824, 660.729632},
            {3.04326502, 0.452323657, 0.167097423}, {2.21912313, 4.41849756, 1.14047536},
            {0.861101144, 1.52367313, 9.31718387}, {336.47716, 244.087763, 75.0720315},
            {164.816659, 240.266137, 299.197473}, {791.216567, 600.977838, 262.283646}}},
        {{{11.921894, 11.540642, 10.6792292}, {157.815423, 127.838571, 50.8406386},
            {258.151032, 212.433096, 119.721079}, {16.724132, 16.1893084, 14.9809103},
            {620.828196, 412.231572, 121.835107}, {2573.08722, 1755.9056, 547.754951}}},
        {{{0.0971982139, 0.0964306004, 0.0954604591}, {0.285965996, 0.282554654, 0.278243306},
            {12.4237552, 11.5987308, 10.5560377}, {96.9353437, 80.6566894, 60.0830734},
            {6.21037409, 0.276471721, 0.158424838}, {0.0159141564, 2.36196555, 10.6924079},
            {84.3479872, 59.6985757, 22.0913395}, {100.901008, 72.6006567, 39.7525936}}},
        {{{0.153273868, 0.151940339, 0.148927402}, {33.2650775, 31.7778368, 28.4174667},
            {2580.99824, 2338.17652, 1789.53052}, {9.32229566, 1.63081495, 0.712436304},
            {614.760034, 383.084416, 115.962774}, {2451.50015, 1364.57384, 252.820887}}},
        {{{0.0453710032, 0.0451775064, 0.0449329818}, {6.60461262, 6.27942383, 5.86844347},
            {95.464623, 79.5597851, 59.4586432}, {2.6829144, 0.0860251777, 0.0552359852},
            {76.2801528, 49.6096164, 14.5740286}, {101.263106, 69.2777991, 33.885017}}}}}};

// A look's settings: the standard look's in its own fields, any other look's in
// its slot.
[[nodiscard]] ToneMapperParameters WithLook(OpenDrtLook look, const OpenDrtLookParameters& settings) noexcept
{
    if (!IsOpenDrtLookSlot(look))
        return StandardSettings(settings);
    ToneMapperParameters parameters{};
    parameters.openDrtLook = look;
    parameters.openDrtLooks[OpenDrtLookSlot(look)] = settings;
    return parameters;
}

// Each look at its own HDR defaults.
[[nodiscard]] OpenDrtLookParameters LookDefaults(OpenDrtLook look) noexcept
{
    return IsOpenDrtLookSlot(look) ? kDefaultOpenDrtLooks[OpenDrtLookSlot(look)] : OpenDrtLookParameters{};
}

// Each look at upstream's values: Standard's Middle Gray and Purity and the
// look's own preset Contrast and Toe, in look order after Standard.
constexpr std::array<OpenDrtLookParameters, kOpenDrtLookCount - 1> kUpstreamLooks{{
    {10.0, 1.05, 0.1, 0.5}, {10.0, 1.6, 0.01, 0.5}, {10.0, 1.5, 0.003, 0.5},
    {10.0, 1.15, 0.04, 0.5}, {10.0, 1.6, 0.01, 0.5}, {10.0, 1.8, 0.001, 0.5}}};

[[nodiscard]] OpenDrtLookParameters UpstreamPreset(OpenDrtLook look) noexcept
{
    return IsOpenDrtLookSlot(look) ? kUpstreamLooks[OpenDrtLookSlot(look)] : kUpstreamStandard;
}

// A look at its profile's defaults.
[[nodiscard]] ToneMapperParameters ProfileDefaults(OpenDrtLook look, bool sdr) noexcept
{
    auto parameters = sdr ? kDefaultSdrToneMapperParameters : ToneMapperParameters{};
    parameters.openDrtLook = look;
    return parameters;
}

// The selected look at this Look Intensity; Standard has none.
[[nodiscard]] ToneMapperParameters AtIntensity(ToneMapperParameters parameters, double intensity) noexcept
{
    const auto look = parameters.openDrtLook;
    if (IsOpenDrtLookSlot(look)) parameters.openDrtLooks[OpenDrtLookSlot(look)].lookIntensity = intensity;
    return parameters;
}

// A zero peak is the sRGB Display preset.
[[nodiscard]] OpenDrtTransformHandle CreateAt(double peak, const ToneMapperParameters& parameters) noexcept
{
    return peak == 0.0 ? CreateSdrOpenDrtTransform(parameters) : CreateOpenDrtTransform(peak, parameters);
}

// Every combination of the four settings' limits, in a look's own settings.
[[nodiscard]] ToneMapperParameters CornerSettings(
    unsigned corner, OpenDrtLook look = OpenDrtLook::standard) noexcept
{
    return WithLook(look, {corner & 1U ? kMaximumOpenDrtMiddleGrayNits : kMinimumOpenDrtMiddleGrayNits,
        corner & 2U ? kMaximumOpenDrtContrast : kMinimumOpenDrtContrast,
        corner & 4U ? kMaximumOpenDrtShadowToe : kMinimumOpenDrtShadowToe,
        corner & 8U ? kMaximumOpenDrtHdrPurity : kMinimumOpenDrtHdrPurity});
}
constexpr unsigned kCornerCount{16};

// The float source against this double port, in every channel.
[[nodiscard]] bool MatchesUpstream(LinearRgb actual, LinearRgb expected) noexcept
{
    const auto matches = [](double port, double source) {
        return std::abs(port - source) <= 2e-5 * std::abs(source) + 1e-5;
    };
    return matches(actual.red, expected.red) && matches(actual.green, expected.green) &&
        matches(actual.blue, expected.blue);
}

void CheckUpstream(const OpenDrtTransform& transform, const UpstreamVector& vector)
{
    FO4HDR_CHECK(MatchesUpstream(EvaluateOpenDrtLutNits(transform, vector.input), vector.output));
}

void TestUpstreamVectors()
{
    const auto upstream = StandardSettings(kUpstreamStandard);
    const auto hdr1000 = CreateOpenDrtTransform(1000.0, upstream);
    FO4HDR_CHECK(hdr1000 != nullptr);
    for (const auto& vector : kHdr1000) CheckUpstream(*hdr1000, vector);
    // The first three vectors are at 300 nits, the others at 4000.
    const auto hdr300 = CreateOpenDrtTransform(300.0, upstream);
    const auto hdr4000 = CreateOpenDrtTransform(4000.0, upstream);
    FO4HDR_CHECK(hdr300 != nullptr);
    FO4HDR_CHECK(hdr4000 != nullptr);
    for (std::size_t index = 0; index < kHdrPeaks.size(); ++index)
        CheckUpstream(index < 3 ? *hdr300 : *hdr4000, kHdrPeaks[index]);
    const auto sdr = CreateSdrOpenDrtTransform(upstream);
    FO4HDR_CHECK(sdr != nullptr);
    for (const auto& vector : kSdr) CheckUpstream(*sdr, vector);
}

void TestUpstreamSliderVectors()
{
    for (const auto& slider : kSliderCases)
    {
        const auto transform = slider.peak == 0.0 ? CreateSdrOpenDrtTransform(slider.parameters) :
            CreateOpenDrtTransform(slider.peak, slider.parameters);
        FO4HDR_CHECK(transform != nullptr);
        if (transform == nullptr) continue;
        for (const auto& vector : slider.vectors) CheckUpstream(*transform, vector);
    }
}

void CheckLookCase(double peak, const ToneMapperParameters& parameters,
    std::span<const UpstreamVector> inputs, std::span<const LinearRgb> outputs)
{
    const auto transform = peak == 0.0 ? CreateSdrOpenDrtTransform(parameters) :
        CreateOpenDrtTransform(peak, parameters);
    FO4HDR_CHECK(transform != nullptr);
    if (transform == nullptr) return;
    for (std::size_t index = 0; index < outputs.size(); ++index)
        CheckUpstream(*transform, {inputs[index].input, outputs[index]});
}

void TestLookVectors()
{
    const auto& sliderInputs = kSliderCases[0].vectors;
    for (const auto& vectors : kLookVectors)
    {
        const auto look = vectors.look;
        const auto presets = WithLook(look, UpstreamPreset(look));
        CheckLookCase(1000.0, presets, kHdr1000, vectors.hdr1000);
        CheckLookCase(300.0, presets, std::span{kHdrPeaks}.first(3), std::span{vectors.hdrPeaks}.first(3));
        CheckLookCase(4000.0, presets, std::span{kHdrPeaks}.last(3), std::span{vectors.hdrPeaks}.last(3));
        CheckLookCase(0.0, presets, kSdr, vectors.sdr);
        CheckLookCase(4000.0, WithLook(look, {20.0, 1.25, 0.05, 1.0}), sliderInputs, vectors.hdrSliders);
        CheckLookCase(0.0, WithLook(look, {5.0, 2.0, 0.0, 0.0}), sliderInputs, vectors.sdrSliders);
    }
}

// In the dark surround of the PQ preset the tonescale meets its grey target
// exactly, whatever its contrast and toe: Middle Gray boosted by 0.13 of itself
// per stop of peak above 100 nits. Contrast Low keeps middle gray plus the
// offset in place at any Look Intensity, so Arriba, Sylvan and Colorful meet it
// too; the creative whites of Aery, Dystopic and Umbra tint it, and Dystopic's
// Contrast High starts below it.
void TestHdrMiddleGray()
{
    for (const auto look : {OpenDrtLook::standard, OpenDrtLook::arriba, OpenDrtLook::sylvan,
             OpenDrtLook::colorful})
        for (const auto& parameters : {WithLook(look, LookDefaults(look)),
                 AtIntensity(WithLook(look, LookDefaults(look)), 0.5), CornerSettings(0, look),
                 CornerSettings(kCornerCount - 1, look)})
            for (const double peak : {300.0, 1000.0, 2000.0, 4000.0})
            {
                const auto transform = CreateOpenDrtTransform(peak, parameters);
                FO4HDR_CHECK(transform != nullptr);
                if (transform == nullptr) continue;
                const auto gray = EvaluateOpenDrtLutNits(*transform, {0.18, 0.18, 0.18});
                const double expected = SelectedOpenDrtParameters(parameters).middleGrayNits *
                    (1.0 + 0.13 * std::log2(peak / 100.0));
                FO4HDR_CHECK(std::abs(gray.green - expected) <= 1e-9 * expected);
                FO4HDR_CHECK(std::abs(gray.red - gray.green) <= 1e-9 * expected);
                FO4HDR_CHECK(std::abs(gray.blue - gray.green) <= 1e-9 * expected);
            }
}

constexpr std::array kPurityColors{LinearRgb{0.18, 0.02, 0.01}, LinearRgb{2.5, 1.2, 0.3},
    LinearRgb{40.0, 6.0, 1.0}, LinearRgb{0.01, 0.03, 0.25}};

// The purity colors' outputs at upstream's Standard values with this HDR Purity,
// at an HDR peak or, at a zero peak, in the sRGB Display preset; none when
// creation fails.
[[nodiscard]] std::vector<LinearRgb> PurityOutputs(double peak, double hdrPurity)
{
    auto settings = kUpstreamStandard;
    settings.hdrPurity = hdrPurity;
    const auto parameters = StandardSettings(settings);
    const auto transform = peak == 0.0 ? CreateSdrOpenDrtTransform(parameters) :
        CreateOpenDrtTransform(peak, parameters);
    std::vector<LinearRgb> outputs;
    if (transform == nullptr) return outputs;
    for (const auto color : kPurityColors) outputs.push_back(EvaluateOpenDrtLutNits(*transform, color));
    return outputs;
}

[[nodiscard]] bool SameRgb(LinearRgb left, LinearRgb right) noexcept
{
    return left.red == right.red && left.green == right.green && left.blue == right.blue;
}

// HDR Purity moves purity toward the peak's own tonescale only above 100 nits,
// so the SDR preset ignores it while HDR does not.
void TestPurity()
{
    const auto sdrLow = PurityOutputs(0.0, kMinimumOpenDrtHdrPurity);
    const auto sdrHigh = PurityOutputs(0.0, kMaximumOpenDrtHdrPurity);
    const auto hdrLow = PurityOutputs(1000.0, kMinimumOpenDrtHdrPurity);
    const auto hdrHigh = PurityOutputs(1000.0, kMaximumOpenDrtHdrPurity);
    for (const auto* outputs : {&sdrLow, &sdrHigh, &hdrLow, &hdrHigh})
        FO4HDR_CHECK(outputs->size() == kPurityColors.size());
    FO4HDR_CHECK(std::ranges::equal(sdrLow, sdrHigh, SameRgb));
    FO4HDR_CHECK(!std::ranges::equal(hdrLow, hdrHigh, SameRgb));
}

// Each setting's range is valid in both presets, and nothing outside it is.
void TestSettingRanges()
{
    struct Range
    {
        double ToneMapperParameters::* member;
        double minimum, maximum;
    };
    constexpr std::array ranges{
        Range{&ToneMapperParameters::openDrtMiddleGrayNits,
            kMinimumOpenDrtMiddleGrayNits, kMaximumOpenDrtMiddleGrayNits},
        Range{&ToneMapperParameters::openDrtContrast, kMinimumOpenDrtContrast, kMaximumOpenDrtContrast},
        Range{&ToneMapperParameters::openDrtShadowToe, kMinimumOpenDrtShadowToe, kMaximumOpenDrtShadowToe},
        Range{&ToneMapperParameters::openDrtHdrPurity, kMinimumOpenDrtHdrPurity, kMaximumOpenDrtHdrPurity}};
    for (const auto& range : ranges)
        for (const double value : {range.minimum, range.maximum, range.minimum - 0.001,
                 range.maximum + 0.001, std::numeric_limits<double>::quiet_NaN()})
        {
            ToneMapperParameters parameters{};
            parameters.*range.member = value;
            const bool valid = value >= range.minimum && value <= range.maximum;
            FO4HDR_CHECK((CreateOpenDrtTransform(1000.0, parameters) != nullptr) == valid);
            FO4HDR_CHECK((CreateSdrOpenDrtTransform(parameters) != nullptr) == valid);
        }
}

void CheckChannels(LinearRgb mapped, double limit)
{
    for (const double channel : {mapped.red, mapped.green, mapped.blue})
    {
        FO4HDR_CHECK(std::isfinite(channel));
        FO4HDR_CHECK(channel >= 0.0);
        FO4HDR_CHECK(channel <= limit);
    }
}

// In every look, at its full and half Look Intensity, neutrals rise
// monotonically from the lifted black, and every channel stays finite and
// nonnegative before the LUT's containment: at the defaults at most 5% over the
// HDR peak and 20% over SDR white, and at every settings corner, as upstream
// reaches 7% and 23% with bright pure red before its clamp, 10% and 25%.
void CheckRampAndRange(const OpenDrtTransform& transform, double limit)
{
    double previous = 0.0;
    for (int stop = -24; stop <= 16; ++stop)
    {
        const double scene = std::ldexp(1.0, stop);
        const auto neutral = EvaluateOpenDrtLutNits(transform, {scene, scene, scene});
        FO4HDR_CHECK(neutral.green > previous);
        previous = neutral.green;
        for (const LinearRgb color : {LinearRgb{scene, 0.0, 0.0}, LinearRgb{0.0, scene, 0.0},
                 LinearRgb{0.0, 0.0, scene}, LinearRgb{scene, scene * 0.5, 0.0}})
            CheckChannels(EvaluateOpenDrtLutNits(transform, color), limit);
    }
}

void CheckLookRampsAndRanges(OpenDrtLook look, double intensity)
{
    const auto hdr = CreateOpenDrtTransform(1000.0, AtIntensity(ProfileDefaults(look, false), intensity));
    const auto sdr = CreateSdrOpenDrtTransform(AtIntensity(ProfileDefaults(look, true), intensity));
    FO4HDR_CHECK(hdr != nullptr);
    FO4HDR_CHECK(sdr != nullptr);
    if (hdr == nullptr || sdr == nullptr) return;
    CheckRampAndRange(*hdr, 1050.0);
    CheckRampAndRange(*sdr, 120.0);
    for (unsigned corner = 0; corner < kCornerCount; ++corner)
    {
        const auto parameters = AtIntensity(CornerSettings(corner, look), intensity);
        for (const double peak : {300.0, 4000.0})
        {
            const auto transform = CreateOpenDrtTransform(peak, parameters);
            FO4HDR_CHECK(transform != nullptr);
            if (transform != nullptr) CheckRampAndRange(*transform, 1.1 * peak);
        }
        const auto sdrCorner = CreateSdrOpenDrtTransform(parameters);
        FO4HDR_CHECK(sdrCorner != nullptr);
        if (sdrCorner != nullptr) CheckRampAndRange(*sdrCorner, 125.0);
    }
}

void TestRangeAndNeutralRamp()
{
    for (std::size_t index = 0; index < kOpenDrtLookCount; ++index)
        for (const double intensity : {1.0, 0.5})
            CheckLookRampsAndRanges(static_cast<OpenDrtLook>(index), intensity);
}

void TestInputs()
{
    const auto transform = CreateOpenDrtTransform(1000.0);
    FO4HDR_CHECK(transform != nullptr);
    const auto black = EvaluateOpenDrtLutNits(*transform, {});
    const auto sanitized = EvaluateOpenDrtLutNits(*transform,
        {std::numeric_limits<double>::quiet_NaN(), -1.0, -0.0});
    FO4HDR_CHECK(black.green > 0.0);
    FO4HDR_CHECK(sanitized.red == black.red);
    FO4HDR_CHECK(sanitized.green == black.green);
    FO4HDR_CHECK(sanitized.blue == black.blue);
    const auto top = EvaluateOpenDrtLutNits(*transform, {1e30, 1e30, 1e30});
    const auto endpoint = EvaluateOpenDrtLutNits(*transform, {65504.0, 65504.0, 65504.0});
    FO4HDR_CHECK(top.green == endpoint.green);
}

void TestPeaks()
{
    for (const double peak : {std::numeric_limits<double>::quiet_NaN(), 99.0, 10001.0,
             std::numeric_limits<double>::infinity()})
        FO4HDR_CHECK(CreateOpenDrtTransform(peak) == nullptr);
    FO4HDR_CHECK(CreateOpenDrtTransform(100.0) != nullptr);
}

// Both tables bake at their edges with only OpenDRT's settings in their key,
// and their black keeps OpenDRT's lifted black by turning off the shader's
// black endpoint.
void TestOperatorTables()
{
    constexpr auto openDrt = ProductionToneMapperAlgorithm::openDrt;
    auto parameters = CornerSettings(kCornerCount - 1);
    parameters.gt7ColorBlend = kMinimumGt7ColorBlend;
    const auto hdr = BuildOperatorLut(openDrt, 1000.0, parameters);
    const auto sdr = BuildSdrOperatorLut(openDrt, parameters);
    FO4HDR_CHECK(hdr.IsValid());
    FO4HDR_CHECK(sdr.IsValid());
    FO4HDR_CHECK(hdr.edge == kOpenDrtOperatorLutEdge);
    FO4HDR_CHECK(sdr.edge == kSdrOpenDrtOperatorLutEdge);
    FO4HDR_CHECK(hdr.toneMapperParameters == ActiveToneMapperParameters(openDrt, parameters));
    FO4HDR_CHECK(hdr.toneMapperParameters.openDrtMiddleGrayNits == kMaximumOpenDrtMiddleGrayNits);
    FO4HDR_CHECK(hdr.toneMapperParameters.gt7ColorBlend == ToneMapperParameters{}.gt7ColorBlend);
    FO4HDR_CHECK(hdr.rgba16 != BuildOperatorLut(openDrt, 1000.0).rgba16);
    FO4HDR_CHECK(sdr.displayPeakNits == kOpenDrtSdrPeakNits);
    FO4HDR_CHECK(SdrOperatorWhiteNits(openDrt) == kOpenDrtSdrPeakNits);
    FO4HDR_CHECK(hdr.rgba16.size() > 3U);
    FO4HDR_CHECK(sdr.rgba16.size() > 3U);
    FO4HDR_CHECK(hdr.rgba16[3] == 0U);
    FO4HDR_CHECK(sdr.rgba16[3] == 0U);
    const auto contained = ContainSdrOperatorOutput(openDrt, {1.2, 0.5, -0.1});
    FO4HDR_CHECK(contained.red == 1.0);
    FO4HDR_CHECK(contained.green == 0.5);
    FO4HDR_CHECK(contained.blue == 0.0);
}

// A look reads only its own settings, every look's settings must stay valid,
// and a look outside the enumeration fails closed.
void TestLookSettings()
{
    constexpr auto umbra = OpenDrtLook::umbra;
    auto parameters = WithLook(umbra, LookDefaults(umbra));
    const auto reference = CreateOpenDrtTransform(1000.0, parameters);
    parameters.openDrtContrast = kMaximumOpenDrtContrast;
    parameters.openDrtLooks[OpenDrtLookSlot(OpenDrtLook::arriba)].middleGrayNits =
        kMaximumOpenDrtMiddleGrayNits;
    const auto othersMoved = CreateOpenDrtTransform(1000.0, parameters);
    parameters.openDrtLooks[OpenDrtLookSlot(umbra)].middleGrayNits = 20.0;
    const auto ownMoved = CreateOpenDrtTransform(1000.0, parameters);
    const auto prepared = reference && othersMoved && ownMoved;
    FO4HDR_CHECK(prepared);
    if (!prepared) return;
    constexpr LinearRgb input{0.5, 0.3, 0.1};
    const auto base = EvaluateOpenDrtLutNits(*reference, input);
    FO4HDR_CHECK(SameRgb(base, EvaluateOpenDrtLutNits(*othersMoved, input)));
    FO4HDR_CHECK(!SameRgb(base, EvaluateOpenDrtLutNits(*ownMoved, input)));
    parameters.openDrtLooks[OpenDrtLookSlot(OpenDrtLook::sylvan)].shadowToe =
        kMaximumOpenDrtShadowToe + 0.001;
    FO4HDR_CHECK(CreateOpenDrtTransform(1000.0, parameters) == nullptr);
    FO4HDR_CHECK(CreateSdrOpenDrtTransform(parameters) == nullptr);
    auto unknown = WithLook(umbra, LookDefaults(umbra));
    unknown.openDrtLook = static_cast<OpenDrtLook>(kOpenDrtLookCount);
    FO4HDR_CHECK(CreateOpenDrtTransform(1000.0, unknown) == nullptr);
    FO4HDR_CHECK(CreateSdrOpenDrtTransform(unknown) == nullptr);
}

// Each look renders at its own measured edges, which AgX's look never changes;
// a look outside the enumeration has none.
void TestLookEdges()
{
    using enum ProductionToneMapperAlgorithm;
    for (std::size_t index = 0; index < kOpenDrtLookCount; ++index)
    {
        const auto look = static_cast<OpenDrtLook>(index);
        for (const auto agxLook : {AgxLook::standard, AgxLook::punchy})
        {
            FO4HDR_CHECK(QualifiedOperatorLutEdge(openDrt, OperatorLutTarget::hdr10, agxLook, look) ==
                kOpenDrtLookOperatorLutEdges[index][0]);
            FO4HDR_CHECK(QualifiedOperatorLutEdge(openDrt, OperatorLutTarget::sdr, agxLook, look) ==
                kOpenDrtLookOperatorLutEdges[index][1]);
        }
    }
    constexpr std::array<std::array<std::uint32_t, 2>, kOpenDrtLookCount> measured{{
        {32, 32}, {34, 32}, {32, 32}, {33, 36}, {32, 32}, {55, 40}, {32, 34}}};
    FO4HDR_CHECK(kOpenDrtLookOperatorLutEdges == measured);
    FO4HDR_CHECK(kOpenDrtLookOperatorLutEdges[0][0] == kOpenDrtOperatorLutEdge);
    FO4HDR_CHECK(kOpenDrtLookOperatorLutEdges[0][1] == kSdrOpenDrtOperatorLutEdge);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(openDrt, OperatorLutTarget::hdr10, AgxLook::standard,
        static_cast<OpenDrtLook>(kOpenDrtLookCount)) == 0U);
    FO4HDR_CHECK(QualifiedOperatorLutEdge(agX, OperatorLutTarget::hdr10, AgxLook::standard,
        OpenDrtLook::umbra) == kAgxOperatorLutEdge);
}

// Standard's tables never depend on another look's settings, and a look's table
// keys only that look's settings, at its own edge, with OpenDRT's lifted black.
void TestLookTables()
{
    constexpr auto openDrt = ProductionToneMapperAlgorithm::openDrt;
    ToneMapperParameters moved{};
    for (auto& settings : moved.openDrtLooks)
        settings = {kMaximumOpenDrtMiddleGrayNits, kMinimumOpenDrtContrast, kMaximumOpenDrtShadowToe,
            kMinimumOpenDrtHdrPurity};
    FO4HDR_CHECK(BuildOperatorLut(openDrt, 1000.0, moved).rgba16 == BuildOperatorLut(openDrt, 1000.0).rgba16);
    FO4HDR_CHECK(BuildSdrOperatorLut(openDrt, moved).rgba16 ==
        BuildSdrOperatorLut(openDrt, ToneMapperParameters{}).rgba16);
    constexpr auto umbra = OpenDrtLook::umbra;
    auto parameters = moved;
    parameters.openDrtLook = umbra;
    parameters.openDrtLooks[OpenDrtLookSlot(umbra)] = LookDefaults(umbra);
    const auto hdr = BuildOperatorLut(openDrt, 1000.0, parameters);
    const auto sdr = BuildSdrOperatorLut(openDrt, parameters);
    FO4HDR_CHECK(hdr.IsValid());
    FO4HDR_CHECK(sdr.IsValid());
    FO4HDR_CHECK(hdr.edge == QualifiedOperatorLutEdge(openDrt, OperatorLutTarget::hdr10, AgxLook::standard, umbra));
    FO4HDR_CHECK(sdr.edge == QualifiedOperatorLutEdge(openDrt, OperatorLutTarget::sdr, AgxLook::standard, umbra));
    FO4HDR_CHECK(hdr.toneMapperParameters == ActiveToneMapperParameters(openDrt, parameters));
    FO4HDR_CHECK(hdr.toneMapperParameters.openDrtLooks[OpenDrtLookSlot(OpenDrtLook::arriba)] ==
        kDefaultOpenDrtLooks[OpenDrtLookSlot(OpenDrtLook::arriba)]);
    FO4HDR_CHECK(hdr.rgba16.size() > 3U && hdr.rgba16[3] == 0U);
    FO4HDR_CHECK(sdr.rgba16.size() > 3U && sdr.rgba16[3] == 0U);
}

constexpr std::array kIntensityInputs{LinearRgb{}, LinearRgb{0.18, 0.18, 0.18},
    LinearRgb{0.5, 0.3, 0.1}, LinearRgb{0.01, 0.03, 0.25}, LinearRgb{2.5, 1.2, 0.3},
    LinearRgb{40.0, 6.0, 1.0}};

// At 0% a look is Standard at the look's own settings, bit for bit, and at 50%
// a color is neither Standard's nor the look's.
void CheckIntensityEnds(OpenDrtLook look, double peak)
{
    const auto settings = LookDefaults(look);
    const auto full = WithLook(look, settings);
    const auto standard = CreateAt(peak, StandardSettings(settings));
    const auto none = CreateAt(peak, AtIntensity(full, 0.0));
    const auto half = CreateAt(peak, AtIntensity(full, 0.5));
    const auto whole = CreateAt(peak, full);
    const auto prepared = standard && none && half && whole;
    FO4HDR_CHECK(prepared);
    if (!prepared) return;
    for (const auto input : kIntensityInputs)
        FO4HDR_CHECK(SameRgb(EvaluateOpenDrtLutNits(*none, input), EvaluateOpenDrtLutNits(*standard, input)));
    constexpr LinearRgb color{0.5, 0.3, 0.1};
    const auto blended = EvaluateOpenDrtLutNits(*half, color);
    FO4HDR_CHECK(!SameRgb(blended, EvaluateOpenDrtLutNits(*none, color)));
    FO4HDR_CHECK(!SameRgb(blended, EvaluateOpenDrtLutNits(*whole, color)));
}

void TestLookIntensity()
{
    for (std::size_t index = 1; index < kOpenDrtLookCount; ++index)
        for (const double peak : {0.0, 300.0, 1000.0, 4000.0})
            CheckIntensityEnds(static_cast<OpenDrtLook>(index), peak);
}

// Look Intensity is valid from 0 to 1, and outside it fails closed whether or
// not its look is selected.
void TestLookIntensityRange()
{
    constexpr auto arriba = OpenDrtLook::arriba;
    for (const double value : {kMinimumOpenDrtLookIntensity, kMaximumOpenDrtLookIntensity,
             kMinimumOpenDrtLookIntensity - 0.001, kMaximumOpenDrtLookIntensity + 0.001,
             std::numeric_limits<double>::quiet_NaN()})
    {
        const bool valid = value >= kMinimumOpenDrtLookIntensity && value <= kMaximumOpenDrtLookIntensity;
        ToneMapperParameters unselected{};
        unselected.openDrtLooks[OpenDrtLookSlot(arriba)].lookIntensity = value;
        for (const auto& parameters : {AtIntensity(WithLook(arriba, LookDefaults(arriba)), value), unselected})
        {
            FO4HDR_CHECK((CreateOpenDrtTransform(1000.0, parameters) != nullptr) == valid);
            FO4HDR_CHECK((CreateSdrOpenDrtTransform(parameters) != nullptr) == valid);
        }
    }
}

}  // namespace

void RunOpenDrtTests()
{
    TestUpstreamVectors();
    TestUpstreamSliderVectors();
    TestLookVectors();
    TestHdrMiddleGray();
    TestPurity();
    TestSettingRanges();
    TestRangeAndNeutralRamp();
    TestInputs();
    TestPeaks();
    TestOperatorTables();
    TestLookSettings();
    TestLookEdges();
    TestLookTables();
    TestLookIntensity();
    TestLookIntensityRange();
}

}  // namespace fo4hdr::tests

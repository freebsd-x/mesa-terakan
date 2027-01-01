COPYRIGHT = '''\
/*
 * Copyright (c) 2026 Vitaliy Triang3l Kuzmin
 *
 * Based in part on the address library for AMD drivers (AddrLib) which is:
 * Copyright (c) 2007-2026 Advanced Micro Devices, Inc. All Rights Reserved.
 * https://github.com/GPUOpen-Drivers/pal/tree/dc99f22e2999cbefb5d46bec9a8beb9a9b6fa5e8/src/core/imported/addrlib
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */
'''

import os
import sys

sys.path.append(os.path.join(os.path.dirname(sys.argv[0]), '../../../util/format'))
import u_format_parse


NUMBER_TYPES_ALWAYS_SIGNED = frozenset(['SNORM', 'SSCALED', 'SINT'])


NUMBER_TYPES_SIGNLESS_COUNTERPARTS = frozenset(['NORM', 'SCALED', 'INT'])


# Returns `None` for both void channels and unsupported number types.
# Void channels are expected to be handled by the caller explicitly.
def get_channel_number_type(channel, is_srgb=False):
    if is_srgb:
        if channel.type == u_format_parse.UNSIGNED and channel.norm:
            return 'SRGB'
    else:
        if channel.type == u_format_parse.UNSIGNED:
            if channel.norm:
                return 'UNORM'
            if channel.pure:
                return 'UINT'
            return 'USCALED'
        if channel.type == u_format_parse.SIGNED:
            if channel.norm:
                return 'SNORM'
            if channel.pure:
                return 'SINT'
            return 'SSCALED'
        if channel.type == u_format_parse.FLOAT:
            return 'FLOAT'
    return None


def number_type_to_signless(number_type):
    if number_type[:1] in {'U', 'S'}:
        signless_number_type = number_type[1:]
        if signless_number_type in NUMBER_TYPES_SIGNLESS_COUNTERPARTS:
            return signless_number_type
    return number_type


DATA_FORMATS_SIGNED_IF_FLOAT = frozenset([
    '16',
    '16_FLOAT',
    '16_16',
    '16_16_FLOAT',
    '16_16_16',
    '16_16_16_FLOAT',
    '16_16_16_16',
    '16_16_16_16_FLOAT',
    '32',
    '32_FLOAT',
    '32_32',
    '32_32_FLOAT',
    '32_32_32',
    '32_32_32_FLOAT',
    '32_32_32_32',
    '32_32_32_32_FLOAT',
])


DATA_FORMATS_FIXED_POINT_WITH_FLOAT_SUFFIX = frozenset([
    '16',
    '16_16',
    '16_16_16',
    '16_16_16_16',
    '32',
    '32_32',
    '32_32_32',
    '32_32_32_32',
    '8_24',
    '24_8',
    '10_11_11',
    '11_11_10',
])


DATA_FORMATS_BLOCK = frozenset([
    '1',
    '1_REVERSED',
    'GB_GR',
    'BG_RG',
    'BC1',
    'BC2',
    'BC3',
    'BC4',
    'BC5',
    'BC6',
    'BC7',
    'CTX1',
])


DATA_FORMATS_EXPAND_3X = frozenset([
    '8_8_8',
    '16_16_16',
    '16_16_16_FLOAT',
    '32_32_32',
    '32_32_32_FLOAT',
])


# The lists of supported number types for data formats may be incomplete, as exhaustive testing
# hasn't been done yet, and the focus was on the formats available in Vulkan and Direct3D 9 and 11.
#
# For CB-compatible formats, the supported number types are from the `CB_COLOR` documentation in the
# 3D Register Reference Guide. TC is expected to have a similar level of support.
#
# The `FLOAT` number type is omitted for non-`_FLOAT` data formats for usage simplicity, because
# only `CB_COLOR` has a value for `FLOAT` in its number type field, while SRVs rely on the data
# format for this purpose.
#
# `SRGB` is supported only for texture SRVs and for RTVs.
# On R8xx/R9xx, `SCALED` is supported only for buffer SRVs.

DATA_FORMAT_NUMBER_TYPES_R89XX = {
    '8': frozenset(['UNORM', 'SNORM', 'USCALED', 'SSCALED', 'UINT', 'SINT']),
    '16': frozenset(['UNORM', 'SNORM', 'USCALED', 'SSCALED', 'UINT', 'SINT']),
    '16_FLOAT': frozenset(['FLOAT']),
    '8_8': frozenset(['UNORM', 'SNORM', 'USCALED', 'SSCALED', 'UINT', 'SINT']),
    '5_6_5': frozenset(['UNORM', 'SNORM']),
    # The 1-bit channel of `1_5_5_5` is always unsigned.
    '1_5_5_5': frozenset(['UNORM', 'SNORM']),
    '4_4_4_4': frozenset(['UNORM', 'SNORM']),
    # See `1_5_5_5` for more info.
    '5_5_5_1': frozenset(['UNORM', 'SNORM']),
    '32': frozenset(['UINT', 'SINT']),
    '32_FLOAT': frozenset(['FLOAT']),
    '16_16': frozenset(['UNORM', 'SNORM', 'USCALED', 'SSCALED', 'UINT', 'SINT']),
    '16_16_FLOAT': frozenset(['FLOAT']),
    '8_24': frozenset(['UNORM', 'UINT']),
    '24_8': frozenset(['UNORM', 'UINT']),
    '10_11_11_FLOAT': frozenset(['FLOAT']),
    # TODO(Triang3l): Signed 2-bit channel (check the interpretation on Evergreen and post-EG).
    '2_10_10_10': frozenset(['UNORM', 'USCALED', 'UINT']),
    '8_8_8_8': frozenset(['UNORM', 'SNORM', 'USCALED', 'SSCALED', 'UINT', 'SINT', 'SRGB']),
    # See `2_10_10_10` for more info.
    '10_10_10_2': frozenset(['UNORM', 'USCALED', 'UINT']),
    'X24_8_32_FLOAT': frozenset(['UINT', 'FLOAT']),
    '32_32': frozenset(['UINT', 'SINT']),
    '32_32_FLOAT': frozenset(['FLOAT']),
    '16_16_16_16': frozenset(['UNORM', 'SNORM', 'USCALED', 'SSCALED', 'UINT', 'SINT']),
    '16_16_16_16_FLOAT': frozenset(['FLOAT']),
    '32_32_32_32': frozenset(['UINT', 'SINT']),
    '32_32_32_32_FLOAT': frozenset(['FLOAT']),
    'GB_GR': frozenset(['UNORM', 'SNORM', 'UINT', 'SINT']),
    'BG_RG': frozenset(['UNORM', 'SNORM', 'UINT', 'SINT']),
    '5_9_9_9_SHAREDEXP': frozenset(['FLOAT']),
    # TODO(Triang3l): 8_8_8?
    # TODO(Triang3l): 16_16_16? Check if supported on Evergreen.
    '32_32_32': frozenset(['UINT', 'SINT']),
    '32_32_32_FLOAT': frozenset(['FLOAT']),
    'BC1': frozenset(['UNORM', 'SRGB']),
    'BC2': frozenset(['UNORM', 'SRGB']),
    'BC3': frozenset(['UNORM', 'SRGB']),
    'BC4': frozenset(['UNORM', 'SNORM']),
    'BC5': frozenset(['UNORM', 'SNORM']),
    # SRV `NUM_FORMAT_ALL` doesn't have a value for floating-point, and the signedness of BC6 is
    # determined by `FORMAT_COMP`.
    'BC6': frozenset(['UNORM', 'SNORM']),
    'BC7': frozenset(['UNORM', 'SRGB']),
}


# Endian swaps for packed formats and for channels of array formats.
DATA_FORMAT_BIG_ENDIAN_SWAP = {
    '16': '8IN16',
    '16_FLOAT': '8IN16',
    '5_6_5': '8IN16',
    '6_5_5': '8IN16',
    '1_5_5_5': '8IN16',
    '4_4_4_4': '8IN16',
    '5_5_5_1': '8IN16',
    '32': '8IN32',
    '32_FLOAT': '8IN32',
    '16_16': '8IN16',
    '16_16_FLOAT': '8IN16',
    '8_24': '8IN32',
    '8_24_FLOAT': '8IN32',
    '24_8': '8IN32',
    '24_8_FLOAT': '8IN32',
    '10_11_11': '8IN32',
    '10_11_11_FLOAT': '8IN32',
    '11_11_10': '8IN32',
    '11_11_10_FLOAT': '8IN32',
    '2_10_10_10': '8IN32',
    '10_10_10_2': '8IN32',
    'X24_8_32_FLOAT': '8IN32',
    '32_32': '8IN32',
    '32_32_FLOAT': '8IN32',
    '16_16_16_16': '8IN16',
    '16_16_16_16_FLOAT': '8IN16',
    '32_32_32_32': '8IN32',
    '32_32_32_32_FLOAT': '8IN32',
    '32_AS_8': '8IN32',
    '32_AS_8_8': '8IN32',
    '5_9_9_9_SHAREDEXP': '8IN32',
    '16_16_16': '8IN16',
    '16_16_16_FLOAT': '8IN16',
    '32_32_32': '8IN32',
    '32_32_32_FLOAT': '8IN32',
    '32_AS_32_32_32_32': '8IN32',
}


# If the number types of all non-void channels are incompatible with each other in a way that it's
# not possible to express the provided combination of them in an SRV or an MRT, returns `None`.
#
# Otherwise returns the number type with specific signedness if it can be specified in an MRT or a
# buffer SRV, which have signedness selection for all channels at once, or a signless number type
# ('NORM', 'SCALED', 'INT') if the signedness varies between channels (excluding the always-unsigned
# alpha channel).
#
# For combined depth / stencil data formats, returns the depth number type if not void, otherwise
# the stencil number type.
#
# Void channels must be specified as `None` in `channel_number_types`, and they are ignored.
def get_all_channels_number_type(data_format, channel_number_types):
    if data_format in {'8_24', '8_24_FLOAT', 'X24_8_32_FLOAT'}:
        return channel_number_types[0 if channel_number_types[0] is not None else 1]
    if data_format in {'24_8', '24_8_FLOAT'}:
        return channel_number_types[1 if channel_number_types[1] is not None else 0]

    # Select which channel is either always treated as unsigned by the hardware regardless of
    # `FORMAT_COMP_ALL`, or for sRGB formats, not sRGB. If it's not void, it must be unsigned in the
    # Mesa format as well.
    always_unsigned_alpha_channel_index = None
    if data_format == '1_5_5_5':
        always_unsigned_alpha_channel_index = 3
    elif data_format == '5_5_5_1':
        always_unsigned_alpha_channel_index = 0
    else:
        if len(channel_number_types) == 4 and 'SRGB' in channel_number_types[:3]:
            always_unsigned_alpha_channel_index = 3
    if (always_unsigned_alpha_channel_index is not None
        and channel_number_types[always_unsigned_alpha_channel_index]
            in NUMBER_TYPES_ALWAYS_SIGNED):
        return None

    # Get the common number type for channels other than `always_unsigned_alpha_channel_index`.

    all_channels_number_type_signless = None
    all_channels_number_type = None

    for channel_index, channel_number_type in enumerate(channel_number_types):
        if channel_index == always_unsigned_alpha_channel_index or channel_number_type is None:
            continue

        channel_number_type_signless = number_type_to_signless(channel_number_type)

        if all_channels_number_type_signless is None:
            # First non-void channel that is not the always-unsigned alpha.
            all_channels_number_type_signless = channel_number_type_signless
            all_channels_number_type = channel_number_type
        else:
            if all_channels_number_type_signless != channel_number_type_signless:
                # Not compatible with for texture SRVs, which have per-channel signedness.
                return None
            if all_channels_number_type != channel_number_type:
                # Not compatible with MRTs and buffer SRVs, which have shared signedness.
                all_channels_number_type = None

    # Check the compatibility of `always_unsigned_alpha_channel_index`, and also fall back to it if
    # it's the only non-void channel.
    if always_unsigned_alpha_channel_index is not None:
        alpha_number_type = channel_number_types[always_unsigned_alpha_channel_index]
        if alpha_number_type is not None:
            if all_channels_number_type_signless is None:
                # Alpha is the only non-void channel, return its number type directly.
                return alpha_number_type
            if all_channels_number_type_signless == 'SRGB':
                if alpha_number_type != 'UNORM':
                    return None
            else:
                if all_channels_number_type_signless != number_type_to_signless(alpha_number_type):
                    return None

    return (all_channels_number_type if all_channels_number_type is not None
            else all_channels_number_type_signless)


class FormatRepresentation:
    # On big-endian hosts, for simplicity, using the little-endian channels and swizzles with
    # hardware endian swap instead of the Mesa format big-endian channels and swizzles.

    def __init__(self):
        self.data_format = None
        # The length of the channel number type list is the number of logical channels in the
        # hardware data format (not including the shared exponent channel, for instance).
        # The number type of void channels must be `None`.
        self.channel_number_types = None
        # May be signless, see the `get_all_channels_number_type` function.
        # For combined depth and stencil, this is the depth number type if not void, or the stencil
        # number type otherwise.
        self.all_channels_number_type = None
        # The stencil component is in the green swizzle if there's depth too, like in Direct3D and in
        # `util_format_description`, but in red in stencil-only formats, as needed for the stencil
        # aspect in Vulkan (and unlike in `util_format_description`, where it's always in green).
        self.swizzles = [
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_1,
        ]


# Returns `None` if the format is completely unsupported for SRV or CB/DB usage.
def get_format_representation_r89xx(pipe_format):
    if pipe_format.name == 'PIPE_FORMAT_NONE':
        # Defined as a regular format in Mesa.
        return None

    representation = FormatRepresentation()

    if pipe_format.layout == u_format_parse.PLAIN:
        pipe_format_nr_channels = pipe_format.nr_channels()

        if pipe_format.colorspace == u_format_parse.RGB:
            data_format_channels = []
            representation.channel_number_types = []
            for channel_index in range(pipe_format_nr_channels):
                channel = pipe_format.le_channels[channel_index]
                data_format_channels.append(str(channel.size))
                representation.channel_number_types.append(get_channel_number_type(channel))
                if (channel.type != u_format_parse.VOID
                    and representation.channel_number_types[-1] is None):
                    return None
            data_format_channels.reverse()
            representation.data_format = '_'.join(data_format_channels)

        elif pipe_format.colorspace == u_format_parse.SRGB:
            # Among plain formats, supported only for `8_8_8_8` by the hardware.
            if pipe_format_nr_channels != 4:
                return None
            representation.channel_number_types = []
            for channel_index, channel in enumerate(pipe_format.le_channels):
                if channel.size != 8:
                    return None
                representation.channel_number_types.append(
                    get_channel_number_type(channel, channel_index != 3))
                if (channel.type != u_format_parse.VOID
                    and representation.channel_number_types[-1] is None):
                    return None
            representation.data_format = '8_8_8_8'

        elif pipe_format.colorspace == u_format_parse.ZS:
            if pipe_format_nr_channels == 1:
                representation.channel_number_types = [
                    get_channel_number_type(pipe_format.le_channels[0]),
                ]
                if pipe_format.le_channels[0].size == 8:
                    if representation.channel_number_types[0] == 'UINT':
                        representation.data_format = '8'
                elif pipe_format.le_channels[0].size == 16:
                    if representation.channel_number_types[0] == 'UNORM':
                        representation.data_format = '16'
                elif pipe_format.le_channels[0].size == 32:
                    if representation.channel_number_types[0] == 'FLOAT':
                        representation.data_format = '32_FLOAT'
            elif pipe_format_nr_channels == 2:
                representation.channel_number_types = [
                    get_channel_number_type(pipe_format.le_channels[0]),
                    get_channel_number_type(pipe_format.le_channels[1]),
                ]
                if pipe_format.le_channels[0].size == 24 and pipe_format.le_channels[1].size == 8:
                    if (pipe_format.le_channels[0].type != u_format_parse.VOID
                        and representation.channel_number_types[0] != 'UNORM'):
                        return None
                    if (pipe_format.le_channels[1].type != u_format_parse.VOID
                        and representation.channel_number_types[1] != 'UINT'):
                        return None
                    representation.data_format = '8_24'
                elif (pipe_format.le_channels[0].size == 8
                      and pipe_format.le_channels[1].size == 24):
                    if (pipe_format.le_channels[0].type != u_format_parse.VOID
                        and representation.channel_number_types[0] != 'UINT'):
                        return None
                    if (pipe_format.le_channels[1].type != u_format_parse.VOID
                        and representation.channel_number_types[1] != 'UNORM'):
                        return None
                    representation.data_format = '24_8'
            elif pipe_format_nr_channels == 3:
                representation.channel_number_types = [
                    # `X24_8_32_FLOAT` has 2 logical channels.
                    get_channel_number_type(pipe_format.le_channels[0]),
                    get_channel_number_type(pipe_format.le_channels[1]),
                ]
                if (pipe_format.le_channels[0].size == 32
                    and pipe_format.le_channels[1].size == 8
                    and pipe_format.le_channels[2].size == 24):
                    if pipe_format.le_channels[2].type != u_format_parse.VOID:
                        return None
                    if (pipe_format.le_channels[0].type != u_format_parse.VOID
                        and representation.channel_number_types[0] != 'FLOAT'):
                        return None
                    if (pipe_format.le_channels[1].type != u_format_parse.VOID
                        and representation.channel_number_types[1] != 'UINT'):
                        return None
                    representation.data_format = 'X24_8_32_FLOAT'

    elif pipe_format.layout == 'subsampled':
        if pipe_format.name in {
            'PIPE_FORMAT_R8G8_B8G8_422_UNORM',
            'PIPE_FORMAT_G8R8_B8R8_422_UNORM',
            'PIPE_FORMAT_B8R8_G8R8_422_UNORM',
            'PIPE_FORMAT_B8G8_R8G8_422_UNORM'}:
            representation.data_format = 'GB_GR'
        elif pipe_format.name in {
            'PIPE_FORMAT_G8R8_G8B8_422_UNORM',
            'PIPE_FORMAT_R8G8_R8B8_422_UNORM',
            'PIPE_FORMAT_R8B8_R8G8_422_UNORM',
            'PIPE_FORMAT_G8B8_G8R8_422_UNORM'}:
            representation.data_format = 'BG_RG'
        representation.channel_number_types = ['UNORM', 'UNORM', 'UNORM']

    elif pipe_format.layout == 'other':
        if pipe_format.name == 'PIPE_FORMAT_R11G11B10_FLOAT':
            representation.data_format = '10_11_11_FLOAT'
            representation.channel_number_types = ['FLOAT', 'FLOAT', 'FLOAT']
        elif pipe_format.name == 'PIPE_FORMAT_R9G9B9E5_FLOAT':
            representation.data_format = '5_9_9_9_SHAREDEXP'
            representation.channel_number_types = ['FLOAT', 'FLOAT', 'FLOAT']

    elif pipe_format.layout == 's3tc':
        if pipe_format.colorspace == u_format_parse.SRGB:
            representation.channel_number_types = ['SRGB', 'SRGB', 'SRGB', 'UNORM']
        else:
            representation.channel_number_types = ['UNORM', 'UNORM', 'UNORM', 'UNORM']

        if pipe_format.name in {'PIPE_FORMAT_DXT1_RGB', 'PIPE_FORMAT_DXT1_SRGB'}:
            representation.data_format = 'BC1'
            representation.channel_number_types[3] = None
        if pipe_format.name in {'PIPE_FORMAT_DXT1_RGBA', 'PIPE_FORMAT_DXT1_SRGBA'}:
            representation.data_format = 'BC1'
        elif pipe_format.name in {'PIPE_FORMAT_DXT3_RGBA', 'PIPE_FORMAT_DXT3_SRGBA'}:
            representation.data_format = 'BC2'
        elif pipe_format.name in {'PIPE_FORMAT_DXT5_RGBA', 'PIPE_FORMAT_DXT5_SRGBA'}:
            representation.data_format = 'BC3'

    elif pipe_format.layout == 'rgtc':
        if pipe_format.name in {'PIPE_FORMAT_RGTC1_UNORM', 'PIPE_FORMAT_LATC1_UNORM'}:
            representation.data_format = 'BC4'
            representation.channel_number_types = ['UNORM']
        elif pipe_format.name in {'PIPE_FORMAT_RGTC1_SNORM', 'PIPE_FORMAT_LATC1_SNORM'}:
            representation.data_format = 'BC4'
            representation.channel_number_types = ['SNORM']
        elif pipe_format.name in {'PIPE_FORMAT_RGTC2_UNORM', 'PIPE_FORMAT_LATC2_UNORM'}:
            representation.data_format = 'BC5'
            representation.channel_number_types = ['UNORM', 'UNORM']
        elif pipe_format.name in {'PIPE_FORMAT_RGTC2_SNORM', 'PIPE_FORMAT_LATC2_SNORM'}:
            representation.data_format = 'BC5'
            representation.channel_number_types = ['SNORM', 'SNORM']

    elif pipe_format.layout == 'bptc':
        if pipe_format.name == 'PIPE_FORMAT_BPTC_RGBA_UNORM':
            representation.data_format = 'BC7'
            representation.channel_number_types = ['UNORM', 'UNORM', 'UNORM', 'UNORM']
        elif pipe_format.name == 'PIPE_FORMAT_BPTC_SRGBA':
            representation.data_format = 'BC7'
            representation.channel_number_types = ['SRGB', 'SRGB', 'SRGB', 'UNORM']
        elif pipe_format.name == 'PIPE_FORMAT_BPTC_RGB_FLOAT':
            representation.data_format = 'BC6'
            # See the comment for BC6 in the `DATA_FORMAT_NUMBER_TYPES_R89XX` definition.
            representation.channel_number_types = ['SNORM', 'SNORM', 'SNORM']
        elif pipe_format.name == 'PIPE_FORMAT_BPTC_RGB_UFLOAT':
            representation.data_format = 'BC6'
            # See the comment for BC6 in the `DATA_FORMAT_NUMBER_TYPES_R89XX` definition.
            representation.channel_number_types = ['UNORM', 'UNORM', 'UNORM']

    if representation.data_format is None:
        # The Mesa format is completely unknown by this generator.
        return None

    assert representation.channel_number_types is not None
    representation.all_channels_number_type = get_all_channels_number_type(
        representation.data_format, representation.channel_number_types)
    if representation.all_channels_number_type is None:
        # Channel number types are not compatible with each other.
        return None

    # At this point `representation.data_format` may be a format that doesn't exist on the hardware
    # at all, or it may be `10_11_11` or `11_11_10` without the `_FLOAT` suffix (even though on
    # R8xx/R9xx it's float-only), because the data format might have simply been constructed by
    # joining the channel sizes in the Mesa format. The following checks must safely filter those
    # cases.

    # For simplicity, allowing data format building not to explicitly produce the `_FLOAT` suffix
    # for channel size combinations that have hardware data formats both without and with the
    # suffix. This must be done only before checking number type compatibility.
    if (representation.all_channels_number_type == 'FLOAT'
        and representation.data_format in DATA_FORMATS_FIXED_POINT_WITH_FLOAT_SUFFIX):
        representation.data_format += '_FLOAT'

    # Check if the data format is actually supported by the hardware at all, and if the channels are
    # compatible with it.
    if representation.data_format not in DATA_FORMAT_NUMBER_TYPES_R89XX:
        return None
    data_format_number_types = DATA_FORMAT_NUMBER_TYPES_R89XX[representation.data_format]
    for channel_number_type in representation.channel_number_types:
        if channel_number_type is not None and channel_number_type not in data_format_number_types:
            return None

    for swizzle_index, swizzle in enumerate(pipe_format.le_swizzles):
        if swizzle != u_format_parse.SWIZZLE_NONE:
            representation.swizzles[swizzle_index] = swizzle
    if (pipe_format.colorspace == u_format_parse.ZS
        and pipe_format.le_swizzles[0] == u_format_parse.SWIZZLE_NONE):
        representation.swizzles[0] = representation.swizzles[1]
        representation.swizzles[1] = u_format_parse.SWIZZLE_0

    return representation


CB_COLOR_SWAP_NAMES = ['STD', 'ALT', 'STD_REV', 'ALT_REV']


CB_COLOR_SWAP_SWIZZLES = {
    1: [
        [
            u_format_parse.SWIZZLE_X,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_1,
        ],
        [
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_X,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_1,
        ],
        [
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_X,
            u_format_parse.SWIZZLE_1,
        ],
        [
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_X,
        ],
    ],
    2: [
        [
            u_format_parse.SWIZZLE_X,
            u_format_parse.SWIZZLE_Y,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_1,
        ],
        [
            u_format_parse.SWIZZLE_X,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_Y,
        ],
        [
            u_format_parse.SWIZZLE_Y,
            u_format_parse.SWIZZLE_X,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_1,
        ],
        [
            u_format_parse.SWIZZLE_Y,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_X,
        ],
    ],
    3: [
        [
            u_format_parse.SWIZZLE_X,
            u_format_parse.SWIZZLE_Y,
            u_format_parse.SWIZZLE_Z,
            u_format_parse.SWIZZLE_1,
        ],
        [
            u_format_parse.SWIZZLE_X,
            u_format_parse.SWIZZLE_Y,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_Z,
        ],
        [
            u_format_parse.SWIZZLE_Z,
            u_format_parse.SWIZZLE_Y,
            u_format_parse.SWIZZLE_X,
            u_format_parse.SWIZZLE_1,
        ],
        [
            u_format_parse.SWIZZLE_Z,
            u_format_parse.SWIZZLE_Y,
            u_format_parse.SWIZZLE_0,
            u_format_parse.SWIZZLE_X,
        ],
    ],
    4: [
        [
            u_format_parse.SWIZZLE_X,
            u_format_parse.SWIZZLE_Y,
            u_format_parse.SWIZZLE_Z,
            u_format_parse.SWIZZLE_W,
        ],
        [
            u_format_parse.SWIZZLE_Z,
            u_format_parse.SWIZZLE_Y,
            u_format_parse.SWIZZLE_X,
            u_format_parse.SWIZZLE_W,
        ],
        [
            u_format_parse.SWIZZLE_W,
            u_format_parse.SWIZZLE_Z,
            u_format_parse.SWIZZLE_Y,
            u_format_parse.SWIZZLE_X,
        ],
        [
            u_format_parse.SWIZZLE_Y,
            u_format_parse.SWIZZLE_Z,
            u_format_parse.SWIZZLE_W,
            u_format_parse.SWIZZLE_X,
        ],
    ],
}


def get_cb_color_swap_index(representation):
    data_format_swap_swizzles = CB_COLOR_SWAP_SWIZZLES[len(representation.channel_number_types)]
    for current_swap_index, current_swap_swizzles in enumerate(data_format_swap_swizzles):
        swap_compatible = True
        for swizzle_index, format_swizzle in enumerate(representation.swizzles):
            # Allow any format channel for export components that don't exist in the Mesa format
            # (they're expected to be disabled in the target mask if that has an effect).
            if format_swizzle == (u_format_parse.SWIZZLE_1 if swizzle_index == 3
                                  else u_format_parse.SWIZZLE_0):
                continue
            # For used export components, require an exact match.
            # This also filters out formats with multiple export components for one format channel,
            # like luminance formats.
            if format_swizzle != current_swap_swizzles[swizzle_index]:
                swap_compatible = False
                break
        if swap_compatible:
            return current_swap_index
    return None


SWIZZLE_NAMES = {
    u_format_parse.SWIZZLE_X: 'X',
    u_format_parse.SWIZZLE_Y: 'Y',
    u_format_parse.SWIZZLE_Z: 'Z',
    u_format_parse.SWIZZLE_W: 'W',
    u_format_parse.SWIZZLE_0: '0',
    u_format_parse.SWIZZLE_1: '1',
}


def main():
    pipe_formats = u_format_parse.parse(sys.argv[1])
    print('/* This file is autogenerated by terascale_formats.py from u_format.yaml. Do not edit '
          'directly. */')
    print(COPYRIGHT)
    print('#include "terascale_format.h"')
    print('')
    print('#include "util/format/u_format.h"')
    print('#include "util/u_endian.h"')
    print('')
    print('struct terascale_format_info const terascale_format_info_r89xx[PIPE_FORMAT_COUNT] = {')
    for pipe_format in pipe_formats:
        representation = get_format_representation_r89xx(pipe_format)
        if representation is None:
            continue
        if pipe_format.le_byte_order:
            print('#if UTIL_ARCH_BIG_ENDIAN')
        signedness_is_per_channel = (
            representation.all_channels_number_type in NUMBER_TYPES_SIGNLESS_COUNTERPARTS)
        print('   [' + pipe_format.name + '] = {')
        print('      .format = TERASCALE_FORMAT_INDEX_' + representation.data_format + ',')
        print(
            '      .number_type = TERASCALE_FORMAT_NUMBER_TYPE_{0}{1},'.format(
                'U' if signedness_is_per_channel else '', representation.all_channels_number_type))
        channels_signed_literal_bits = []
        for channel_number_type in reversed(representation.channel_number_types):
            channels_signed_literal_bits.append(
                '1' if (channel_number_type in NUMBER_TYPES_ALWAYS_SIGNED
                        or (channel_number_type == 'FLOAT'
                            and representation.data_format in DATA_FORMATS_SIGNED_IF_FLOAT))
                else '0')
        print('      .channels_signed = 0b' + ''.join(channels_signed_literal_bits) + ',')
        print('      .swizzle = (uint32_t)TERASCALE_SWIZZLE_' +
              SWIZZLE_NAMES[representation.swizzles[0]] + ' |')
        print('                 ((uint32_t)TERASCALE_SWIZZLE_' +
              SWIZZLE_NAMES[representation.swizzles[1]] + ' << 3) |')
        print('                 ((uint32_t)TERASCALE_SWIZZLE_' +
              SWIZZLE_NAMES[representation.swizzles[2]] + ' << (3 * 2)) |')
        print('                 ((uint32_t)TERASCALE_SWIZZLE_' +
              SWIZZLE_NAMES[representation.swizzles[3]] + ' << (3 * 3)),')
        cb_color_swap_index = get_cb_color_swap_index(representation)
        if cb_color_swap_index is not None:
            print('      .cb_color_swap = TERASCALE_FORMAT_CB_COLOR_SWAP_' +
                  CB_COLOR_SWAP_NAMES[cb_color_swap_index] + ',')
        supports_sq_texture_fetch = (
            number_type_to_signless(representation.all_channels_number_type) != 'SCALED')
        if supports_sq_texture_fetch:
            print('      .supports_sq_texture_fetch = 1,')
        if (not signedness_is_per_channel
            and representation.data_format not in DATA_FORMATS_BLOCK):
            if representation.all_channels_number_type != 'SRGB':
                print('      .supports_sq_vertex_fetch = 1,')
            # (The kernel drivers refuse drawing to a shared exponent.)
            if (supports_sq_texture_fetch and cb_color_swap_index is not None
                and representation.data_format not in DATA_FORMATS_EXPAND_3X
                and representation.data_format != '5_9_9_9_SHAREDEXP'):
                print('      .supports_cb_color = 1,')
        if (not pipe_format.le_byte_order
            and representation.data_format in DATA_FORMAT_BIG_ENDIAN_SWAP):
            print('#if UTIL_ARCH_BIG_ENDIAN')
            print('      .host_endian_swap = TERASCALE_ENDIAN_SWAP_' +
                  DATA_FORMAT_BIG_ENDIAN_SWAP[representation.data_format] + ',')
            print('#endif')
        print('   },')
        if pipe_format.le_byte_order:
            print('#endif')
    print('};')


if __name__ == '__main__':
    main()

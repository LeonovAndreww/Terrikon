/*****************************************************************************
 * smart_clip_h264.cpp: make a closed entry at an AVC recovery point
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "smart_clip_h264.hpp"
#include "../../../packetizer/h264_nal.h"

#include <memory>
#include <optional>

namespace terrikon {
namespace {

const uint8_t *nalBytes(QByteArrayView nal)
{
    return reinterpret_cast<const uint8_t *>(nal.data());
}

QByteArray escapeNal(uint8_t header, QByteArrayView rbsp)
{
    QByteArray nal;
    nal.reserve(rbsp.size() + 1);
    nal.append(char(header));
    int zeroes = 0;
    for (char c : rbsp)
    {
        if (zeroes == 2 && quint8(c) < 4)
        {
            nal.append(char(3));
            zeroes = 0;
        }
        nal.append(c);
        zeroes = c == 0 ? zeroes + 1 : 0;
    }
    return nal;
}

void copyBits(bs_t &to, bs_t &from, size_t count)
{
    while (count)
    {
        const unsigned chunk = count < 24 ? count : 24;
        bs_write(&to, chunk, bs_read(&from, chunk));
        count -= chunk;
    }
}

struct PpsFlags
{
    bool cabac;
    bool deblocking;
};

bool readPpsFlags(QByteArrayView nal, PpsFlags &flags)
{
    const auto rbsp = avcRbsp(nal.sliced(1));
    bs_t bits;
    bs_init(&bits, rbsp.constData(), rbsp.size());
    bs_read_ue(&bits); // pic_parameter_set_id
    bs_read_ue(&bits); // seq_parameter_set_id
    flags.cabac = bs_read1(&bits);
    bs_skip(&bits, 1); // bottom_field_pic_order_in_frame_present_flag
    if (bs_read_ue(&bits) != 0) // no flexible macroblock ordering
        return false;
    bs_read_ue(&bits); // num_ref_idx_l0_default_active_minus1
    bs_read_ue(&bits); // num_ref_idx_l1_default_active_minus1
    bs_skip(&bits, 3); // weighted_pred_flag and weighted_bipred_idc
    bs_read_se(&bits); // pic_init_qp_minus26
    bs_read_se(&bits); // pic_init_qs_minus26
    bs_read_se(&bits); // chroma_qp_index_offset
    flags.deblocking = bs_read1(&bits);
    return !bs_error(&bits);
}

struct RefOperation
{
    unsigned code;
    unsigned argument;
    size_t begin;
    size_t end;
};

struct Slice
{
    QByteArray rbsp;
    QList<RefOperation> operations;
    bool cabac = false;
    unsigned type = 0;
    unsigned frameNum = 0;
    size_t idPosition = 0;
    size_t marking = 0;
    size_t afterMarking = 0;
    size_t endOfHeader = 0;
};

bool skipReferenceLists(bs_t &bits, const Slice &slice, const h264_picture_parameter_set_t &pps,
                        bool chroma)
{
    const bool b = slice.type == 1;
    if (b)
        bs_skip(&bits, 1); // direct_spatial_mv_pred_flag
    unsigned counts[] = {pps.num_ref_idx_l01_default_active_minus1[0],
                         pps.num_ref_idx_l01_default_active_minus1[1]};
    if (bs_read1(&bits))
    {
        counts[0] = bs_read_ue(&bits);
        if (b)
            counts[1] = bs_read_ue(&bits);
    }
    if (counts[0] > 31 || counts[1] > 31)
        return false;
    const int lists = b ? 2 : 1;
    for (int list = 0; list < lists; ++list)
    {
        if (!bs_read1(&bits))
            continue;
        for (auto op = bs_read_ue(&bits); op != 3; op = bs_read_ue(&bits))
        {
            if (op > 3 || bs_error(&bits))
                return false;
            bs_read_ue(&bits);
        }
    }
    if ((b && pps.weighted_bipred_idc == 1) || (!b && pps.weighted_pred_flag))
    {
        bs_read_ue(&bits); // luma_log2_weight_denom
        if (chroma)
            bs_read_ue(&bits);
        for (int list = 0; list < lists; ++list)
        {
            for (unsigned ref = 0; ref <= counts[list]; ++ref)
            {
                if (bs_read1(&bits))
                {
                    bs_read_se(&bits);
                    bs_read_se(&bits);
                }
                if (chroma && bs_read1(&bits))
                    for (int i = 0; i < 4; ++i)
                        bs_read_se(&bits);
            }
        }
    }
    return !bs_error(&bits);
}

std::optional<Slice> readReferenceSlice(QByteArrayView nal, const AvcConfiguration &avc)
{
    Slice slice;
    slice.rbsp = avcRbsp(nal.sliced(1));
    bs_t bits;
    bs_init(&bits, slice.rbsp.constData(), slice.rbsp.size());
    bs_read_ue(&bits); // first_mb_in_slice
    const auto sliceType = bs_read_ue(&bits);
    const auto ppsId = bs_read_ue(&bits);
    if (sliceType > 9 || sliceType % 5 > 2 || ppsId > H264_PPS_ID_MAX || bs_error(&bits))
        return {};
    slice.type = sliceType % 5;

    const auto ppsNal = avc.parameterSet(H264_NAL_PPS, ppsId);
    PpsFlags flags{};
    if (ppsNal.isEmpty() || !readPpsFlags(ppsNal, flags))
        return {};
    slice.cabac = flags.cabac;
    const std::unique_ptr<h264_picture_parameter_set_t, decltype(&h264_release_pps)>
        pps(h264_decode_pps(nalBytes(ppsNal), ppsNal.size(), true), h264_release_pps);
    if (!pps)
        return {};
    const auto spsNal = avc.parameterSet(H264_NAL_SPS, pps->i_sps_id);
    if (spsNal.isEmpty())
        return {};
    const std::unique_ptr<h264_sequence_parameter_set_t, decltype(&h264_release_sps)>
        sps(h264_decode_sps(nalBytes(spsNal), spsNal.size(), true), h264_release_sps);
    if (!sps || !sps->frame_mbs_only_flag || sps->b_separate_colour_planes_flag
            || sps->i_pic_order_cnt_type == 1 || sps->vui.b_hrd_parameters_present_flag)
        return {};

    slice.frameNum = bs_read(&bits, sps->i_log2_max_frame_num + 4);
    slice.idPosition = bs_pos(&bits);
    if (sps->i_pic_order_cnt_type == 0)
    {
        bs_skip(&bits, sps->i_log2_max_pic_order_cnt_lsb + 4);
        if (pps->i_pic_order_present_flag)
            bs_read_se(&bits);
    }
    if (pps->i_redundant_pic_present_flag && bs_read_ue(&bits) != 0)
        return {};
    if (slice.type != 2 && !skipReferenceLists(bits, slice, *pps, sps->i_chroma_idc != 0))
        return {};

    slice.marking = bs_pos(&bits);
    if (bs_read1(&bits))
    {
        for (;;)
        {
            const auto begin = bs_pos(&bits);
            const auto op = bs_read_ue(&bits);
            if (op > 6 || bs_error(&bits))
                return {};
            if (op == 0)
                break;
            const auto arg = op == 5 ? 0 : bs_read_ue(&bits);
            if (op == 3)
                bs_read_ue(&bits);
            slice.operations.append({unsigned(op), unsigned(arg), begin, bs_pos(&bits)});
        }
    }
    slice.afterMarking = bs_pos(&bits);
    if (flags.cabac && slice.type != 2)
        bs_read_ue(&bits); // cabac_init_idc
    bs_read_se(&bits); // slice_qp_delta
    if (flags.deblocking && bs_read_ue(&bits) != 1)
    {
        bs_read_se(&bits);
        bs_read_se(&bits);
    }
    slice.endOfHeader = bs_pos(&bits);
    if (bs_error(&bits))
        return {};
    return slice;
}

QByteArray rewriteSlice(QByteArrayView nal, const Slice &slice, bool idr,
                        const QList<RefOperation> &kept)
{
    // Keep macroblock data at the same bit offset within a byte, including
    // the alignment used by CAVLC I_PCM. For CABAC, regenerate alignment.
    const size_t oldMarking = slice.afterMarking - slice.marking;
    size_t newMarking = 2;
    for (const auto &op : kept)
        newMarking += op.end - op.begin;
    unsigned idBits = idr ? 3 : 0; // idr_pic_id = 1, distinct from x264's first IDR
    if (!slice.cabac)
    {
        if (idr)
            while ((idBits + newMarking + 8 - oldMarking % 8) % 8 != 0 && idBits < 9)
                idBits += 2;
        if (idBits >= 9 || (idBits + newMarking) % 8 != oldMarking % 8)
            return {};
    }
    QByteArray output(slice.rbsp.size() + 8, '\0');
    bs_t writer, reader;
    bs_init(&reader, slice.rbsp.constData(), slice.rbsp.size());
    bs_write_init(&writer, output.data(), output.size());
    const uint8_t header = quint8(nal[0]);
    if (idr)
    {
        copyBits(writer, reader, slice.idPosition);
        bs_write(&writer, idBits, 1u << (idBits / 2)); // ue(v): zeros, one, zeros
        copyBits(writer, reader, slice.marking - slice.idPosition);
        bs_write(&writer, 2, 0); // output older pictures, short-term IDR reference
    }
    else
    {
        copyBits(writer, reader, slice.marking);
        bs_write(&writer, 1, 1); // keep adaptive marking, even if the list is now empty
        for (const auto &op : kept)
        {
            bs_skip(&reader, op.begin - bs_pos(&reader));
            copyBits(writer, reader, op.end - op.begin);
        }
        bs_write(&writer, 1, 1); // memory_management_control_operation = 0
    }
    bs_skip(&reader, slice.afterMarking - bs_pos(&reader));
    copyBits(writer, reader, slice.endOfHeader - slice.afterMarking);
    if (slice.cabac)
    {
        bs_skip(&reader, (8 - slice.endOfHeader % 8) % 8);
        if (const unsigned align = (8 - bs_pos(&writer) % 8) % 8)
            bs_write(&writer, align, 0xff);
    }
    if (bs_error(&reader))
        return {};
    copyBits(writer, reader, slice.rbsp.size() * 8 - bs_pos(&reader));
    if (bs_error(&writer) || bs_pos(&writer) % 8)
        return {};
    output.resize(bs_pos(&writer) / 8);
    return escapeNal(idr ? (header & 0x60) | H264_NAL_SLICE_IDR : header, output);
}

// An exact recovery I picture does not use previous reference pictures.
// Promote it to an IDR to start a new coded video sequence without changing
// picture-order differences or recompressing macroblocks.
QByteArray refreshSlice(QByteArrayView nal, const AvcConfiguration &avc)
{
    if (!(quint8(nal[0]) & 0x60))
        return {};
    const auto slice = readReferenceSlice(nal, avc);
    // Nonzero frame_num would require editing numbering throughout the
    // sequence. Also reject operations that introduce a long-term reference.
    if (!slice || slice->type != 2 || slice->frameNum != 0)
        return {};
    for (const auto &op : slice->operations)
        if (op.code > 3)
            return {};
    return rewriteSlice(nal, *slice, true, {});
}

void appendNal(QByteArray &sample, QByteArrayView nal)
{
    char length[4];
    qToBigEndian<quint32>(nal.size(), length);
    sample.append(length, sizeof(length));
    sample.append(nal.data(), nal.size());
}

} // namespace

QByteArray avcRefresh(QByteArrayView payload, const AvcConfiguration &avc)
{
    QByteArray sample;
    bool refreshed = false;
    AvcNals nals(payload, avc.lengthSize());
    for (auto nal = nals.next(); !nal.isEmpty(); nal = nals.next())
    {
        switch (avcNalType(nal))
        {
            case H264_NAL_SLICE:
            {
                const QByteArray idr = refreshSlice(nal, avc);
                if (idr.isEmpty())
                    return {};
                appendNal(sample, idr);
                refreshed = true;
                break;
            }
            case H264_NAL_SEI:
            case H264_NAL_AU_DELIMITER:
            case H264_NAL_FILLER_DATA:
                appendNal(sample, nal);
                break;
            case H264_NAL_SPS:
            case H264_NAL_PPS:
                if (!avc.hasSet(nal))
                    return {};
                break;
            default:
                return {};
        }
    }
    return nals.valid() && refreshed ? sample : QByteArray();
}

// The first few reference pictures after a promoted IDR may still ask to
// unmark frames from the previous GOP. A short-term difference larger than
// distance from the new IDR can only refer to a discarded frame. Once
// frame_num wraps, no valid difference can refer to those pictures anymore.
bool avcPrunePriorReferences(QByteArrayView payload, const AvcConfiguration &avc,
                             std::optional<unsigned> &previous, QByteArray &rewritten)
{
    AvcNals nals(payload, avc.lengthSize());
    QByteArray sample;
    std::optional<unsigned> picture;
    bool changed = false;
    bool reset = false;
    for (auto nal = nals.next(); !nal.isEmpty(); nal = nals.next())
    {
        const auto type = avcNalType(nal);
        if (type == H264_NAL_SLICE_IDR)
        {
            previous.reset();
            return true;
        }
        if (type == H264_NAL_SPS || type == H264_NAL_PPS)
        {
            if (!avc.hasSet(nal))
                return false;
            continue;
        }
        if (type == H264_NAL_SLICE && (quint8(nal[0]) & 0x60))
        {
            const auto slice = readReferenceSlice(nal, avc);
            if (!slice || (picture && *picture != slice->frameNum))
                return false;
            picture = slice->frameNum;
            if (*picture < *previous)
            {
                previous.reset();
                return true;
            }

            QList<RefOperation> kept;
            for (const auto &op : slice->operations)
            {
                // Long-term reference management in this short prefix
                // needs more state than a short-term frame_num difference.
                if (op.code != 1 && op.code != 5)
                    return false;
                if (op.code == 5)
                    reset = true;
                if (op.code != 1 || op.argument < *picture)
                    kept.append(op);
            }
            if (kept.size() != slice->operations.size())
            {
                const auto data = rewriteSlice(nal, *slice, false, kept);
                if (data.isEmpty())
                    return false;
                appendNal(sample, data);
                changed = true;
                continue;
            }
        }
        appendNal(sample, nal);
    }
    if (changed)
        rewritten = std::move(sample);
    if (reset)
        previous.reset();
    else if (picture)
        previous = picture;
    return nals.valid();
}


}

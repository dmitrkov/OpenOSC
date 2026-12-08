// The Bulk-Only Transport of Recovery's USB disk (vendor/usb/Class/MSC/Src/usbd_msc_bot.c) when the storage
// fails a write inside a WRITE command's data stage. Expected behaviour: USB Mass Storage Class Bulk-Only
// Transport 1.0, 6.7.3 (the device ends the transfer early by stalling the Bulk-Out pipe; the host clears
// that pipe, then reads the status, and after a stall there clears Bulk-In and reads it again; the residue
// is the data not processed), 5.2 (the status wrapper) and 5.3.4 (Reset Recovery: reset, Bulk-In, Bulk-Out).
#include "usbd_msc.h"
#include <unity.h>
#include <cstring>

namespace {
constexpr uint8_t In = 0x81, Out = 0x01;
constexpr uint32_t Sector = MSC_MEDIA_PACKET; // One chunk of the data stage is one 4 KiB sector.
constexpr uint32_t Tag = 0x11223344;

USBD_HandleTypeDef device;
USBD_MSC_BOT_HandleTypeDef msc;

struct Bus {
    unsigned outStalls, inStalls, statuses, commandArms;
    uint32_t received;
    USBD_MSC_BOT_CSWTypeDef status;
} bus;
bool storageFails;

// The host's WRITE(10) for `sectors` sectors arrives in its command wrapper.
void beginWrite(uint32_t sectors) {
    msc.cbw.dSignature = USBD_BOT_CBW_SIGNATURE;
    msc.cbw.dTag = Tag;
    msc.cbw.dDataLength = sectors * Sector;
    msc.cbw.bmFlags = 0; // Host to device.
    msc.cbw.bLUN = 0;
    msc.cbw.bCBLength = 10;
    msc.cbw.CB[0] = 0x2A;
    bus.received = USBD_BOT_CBW_LENGTH;
    MSC_BOT_DataOut(&device, Out);
}
void chunk(uint32_t bytes, bool stored) {
    bus.received = bytes;
    storageFails = !stored;
    MSC_BOT_DataOut(&device, Out);
}
// The host's CLEAR_FEATURE(ENDPOINT_HALT), as the class's setup handler passes it on.
void clearHalt(uint8_t endpoint) { MSC_BOT_CplClrFeature(&device, endpoint); }
void statusDelivered() { MSC_BOT_DataIn(&device, In); }
// Two of three sectors stay unwritten: the second chunk fails with the third still to come.
void failSecondOfThree() {
    beginWrite(3);
    chunk(Sector, true);
    chunk(Sector, false);
}
void assertFailedStatus(uint32_t residue) {
    TEST_ASSERT_EQUAL_HEX32(USBD_BOT_CSW_SIGNATURE, bus.status.dSignature);
    TEST_ASSERT_EQUAL_HEX32(Tag, bus.status.dTag);
    TEST_ASSERT_EQUAL_UINT32(residue, bus.status.dDataResidue);
    TEST_ASSERT_EQUAL_UINT8(USBD_CSW_CMD_FAILED, bus.status.bStatus);
}
}

extern "C" {
uint8_t MSCInEpAdd = In;
uint8_t MSCOutEpAdd = Out;

// The SCSI layer's part of a write (usbd_msc_scsi.c): an accepted command opens the data stage, a stored
// chunk lowers the residue, a failed one returns an error with nothing armed.
int8_t SCSI_ProcessCmd(USBD_HandleTypeDef *, uint8_t, uint8_t *) {
    if (msc.bot_state == USBD_BOT_IDLE) {
        msc.bot_state = USBD_BOT_DATA_OUT;
        return 0;
    }
    if (storageFails) return -1;
    msc.csw.dDataResidue -= bus.received;
    return 0;
}
void SCSI_SenseCode(USBD_HandleTypeDef *, uint8_t, uint8_t, uint8_t) {}

USBD_StatusTypeDef USBD_LL_StallEP(USBD_HandleTypeDef *, uint8_t endpoint) {
    ++(endpoint == Out ? bus.outStalls : bus.inStalls);
    return USBD_OK;
}
USBD_StatusTypeDef USBD_LL_ClearStallEP(USBD_HandleTypeDef *, uint8_t) { return USBD_OK; }
USBD_StatusTypeDef USBD_LL_FlushEP(USBD_HandleTypeDef *, uint8_t) { return USBD_OK; }
USBD_StatusTypeDef USBD_LL_Transmit(USBD_HandleTypeDef *, uint8_t endpoint, uint8_t *data, uint32_t size) {
    if (endpoint == In && size == USBD_BOT_CSW_LENGTH) {
        ++bus.statuses;
        std::memcpy(&bus.status, data, size);
    }
    return USBD_OK;
}
USBD_StatusTypeDef USBD_LL_PrepareReceive(USBD_HandleTypeDef *, uint8_t endpoint, uint8_t *data, uint32_t size) {
    if (endpoint == Out && data == reinterpret_cast<uint8_t *>(&msc.cbw) && size == USBD_BOT_CBW_LENGTH)
        ++bus.commandArms;
    return USBD_OK;
}
uint32_t USBD_LL_GetRxDataSize(USBD_HandleTypeDef *, uint8_t) { return bus.received; }
}

void setUp() {
    std::memset(&device, 0, sizeof device);
    std::memset(&msc, 0, sizeof msc);
    bus = {};
    storageFails = false;
    device.pClassDataCmsit[0] = &msc;
}
void tearDown() {}

void test_a_failed_chunk_with_data_still_to_come_halts_bulk_out() {
    failSecondOfThree();
    TEST_ASSERT_EQUAL_UINT(1, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(0, bus.inStalls);
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);    // The host is still in its data stage.
    TEST_ASSERT_EQUAL_UINT(0, bus.commandArms); // Its data must not be read as the next command.
}
void test_the_status_waits_for_the_bulk_out_halt_to_be_cleared() {
    failSecondOfThree();
    clearHalt(In); // Not the pipe that was halted.
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    clearHalt(Out);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertFailedStatus(2 * Sector);
}
void test_the_next_command_is_received_only_after_the_failed_status() {
    failSecondOfThree();
    clearHalt(Out);
    TEST_ASSERT_EQUAL_UINT(0, bus.commandArms);
    statusDelivered();
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
    TEST_ASSERT_EQUAL_UINT(1, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
}
void test_a_bulk_in_clear_halt_repeats_the_failed_status() {
    failSecondOfThree();
    clearHalt(Out);
    clearHalt(Out); // No longer halted: nothing to answer.
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    clearHalt(In);
    TEST_ASSERT_EQUAL_UINT(2, bus.statuses);
    assertFailedStatus(2 * Sector);
    TEST_ASSERT_EQUAL_UINT(0, bus.commandArms);
    statusDelivered();
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
}
void test_a_reset_leaves_the_halted_write_without_a_status() {
    failSecondOfThree();
    MSC_BOT_Reset(&device);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    clearHalt(In); // The rest of the host's reset recovery.
    clearHalt(Out);
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
}
void test_a_failed_last_chunk_is_answered_at_once() {
    beginWrite(2);
    chunk(Sector, true);
    chunk(Sector, false); // The host has no more data to send.
    TEST_ASSERT_EQUAL_UINT(0, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertFailedStatus(Sector);
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
}
void test_a_short_chunk_is_answered_at_once() {
    beginWrite(3);
    chunk(512, false); // A short packet ended the host's data stage; the SCSI layer rejects it.
    TEST_ASSERT_EQUAL_UINT(0, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(1, bus.statuses);
    assertFailedStatus(3 * Sector);
    TEST_ASSERT_EQUAL_UINT(1, bus.commandArms);
    TEST_ASSERT_EQUAL_UINT8(USBD_BOT_IDLE, msc.bot_state);
}
void test_a_stored_chunk_neither_halts_nor_answers() {
    beginWrite(3);
    chunk(Sector, true);
    TEST_ASSERT_EQUAL_UINT(0, bus.outStalls);
    TEST_ASSERT_EQUAL_UINT(0, bus.inStalls);
    TEST_ASSERT_EQUAL_UINT(0, bus.statuses);
    TEST_ASSERT_EQUAL_UINT(0, bus.commandArms);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_failed_chunk_with_data_still_to_come_halts_bulk_out);
    RUN_TEST(test_the_status_waits_for_the_bulk_out_halt_to_be_cleared);
    RUN_TEST(test_the_next_command_is_received_only_after_the_failed_status);
    RUN_TEST(test_a_bulk_in_clear_halt_repeats_the_failed_status);
    RUN_TEST(test_a_reset_leaves_the_halted_write_without_a_status);
    RUN_TEST(test_a_failed_last_chunk_is_answered_at_once);
    RUN_TEST(test_a_short_chunk_is_answered_at_once);
    RUN_TEST(test_a_stored_chunk_neither_halts_nor_answers);
    return UNITY_END();
}

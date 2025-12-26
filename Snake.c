#include <Uefi.h>
#include <Library/UefiLib.h>
#include <Library/UefiApplicationEntryPoint.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/BaseMemoryLib.h>
#include <Protocol/GraphicsOutput.h>

STATIC
UINT32
hexToBGRA(UINT32 hex)
{
    UINT8 r = (hex >> 16) & 0xFF;
    UINT8 g = (hex >> 8) & 0xFF;
    UINT8 b = hex & 0xFF;

    return (r << 16) | (g << 8) | b;
}

static UINT32 RngState = 0;

static inline UINT64 ReadCntvct(void)
{
    UINT64 val;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(val));
    return val;
}

void InitRandom(void)
{
    RngState = (UINT32)ReadCntvct();
    if (RngState == 0)
        RngState = 1;
}

UINT32 RandomU32(void)
{
    UINT32 x = RngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    RngState = x;
    return x;
}

#define MAX_NODES 1024
typedef struct
{
    UINT32 x;
    UINT32 y;
} node;

typedef struct
{
    node *Buffer;
    UINTN Capacity;
    UINTN Head;
    UINTN Tail;
    UINTN Size;
} RING_BUFFER;

VOID RingBufferInit(
    RING_BUFFER *Rb,
    VOID *BackingMemory,
    UINTN Capacity)
{
    Rb->Buffer = BackingMemory;
    Rb->Capacity = Capacity;
    Rb->Head = 0;
    Rb->Tail = 0;
    Rb->Size = 0;
}

BOOLEAN
RingBufferPushBack(
    RING_BUFFER *Rb,
    node Value)
{
    if (Rb->Size == Rb->Capacity)
        return FALSE;

    Rb->Buffer[Rb->Tail] = Value;
    Rb->Tail = (Rb->Tail + 1) % Rb->Capacity;
    Rb->Size++;
    return TRUE;
}

BOOLEAN
RingBufferPushFront(
    RING_BUFFER *Rb,
    node Value)
{
    if (Rb->Size == Rb->Capacity)
        return FALSE;

    Rb->Head = (Rb->Head + Rb->Capacity - 1) % Rb->Capacity;
    Rb->Buffer[Rb->Head] = Value;
    Rb->Size++;
    return TRUE;
}

BOOLEAN
RingBufferPopFront(
    RING_BUFFER *Rb,
    node *Out)
{
    if (Rb->Size == 0)
        return FALSE;

    *Out = Rb->Buffer[Rb->Head];
    Rb->Head = (Rb->Head + 1) % Rb->Capacity;
    Rb->Size--;
    return TRUE;
}

BOOLEAN
RingBufferPopBack(
    RING_BUFFER *Rb,
    node *Out)
{
    if (Rb->Size == 0)
        return FALSE;

    Rb->Tail = (Rb->Tail + Rb->Capacity - 1) % Rb->Capacity;
    *Out = Rb->Buffer[Rb->Tail];
    Rb->Size--;
    return TRUE;
}

BOOLEAN
RingBufferPeekFront(
    RING_BUFFER *Rb,
    node *Out)
{
    if (Rb->Size == 0)
        return FALSE;

    *Out = Rb->Buffer[Rb->Head];
    return TRUE;
}

STATIC node mRingBufStorage[1024];
STATIC RING_BUFFER snakeBuf;

void DrawRect(
    UINT32 *fb,
    UINT32 stride,
    UINT32 x,
    UINT32 y,
    UINT32 width,
    UINT32 height,
    UINT32 color)
{

    for (UINT32 j = 0; j < height; j++)
    {
        for (UINT32 i = 0; i < width; i++)
        {
            fb[(y + j) * stride + (x + i)] = color;
        }
    }
}

#define COLOR_BG hexToBGRA(0x1b242b)
#define SNAKE hexToBGRA(0x1286e0)
#define FOOD hexToBGRA(0x7554e3)

EFI_STATUS
EFIAPI
UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE *SystemTable)
{
    RingBufferInit(&snakeBuf, mRingBufStorage, sizeof(mRingBufStorage) / sizeof(node));
    InitRandom();

    EFI_STATUS Status;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;

    Status = gBS->LocateProtocol(
        &gEfiGraphicsOutputProtocolGuid,
        NULL,
        (VOID **)&Gop);

    if (EFI_ERROR(Status))
    {
        Print(L"GOP not found\n");
        return Status;
    }

    UINT32 hRes = Gop->Mode->Info->HorizontalResolution;
    UINT32 vRes = Gop->Mode->Info->VerticalResolution;

    EFI_INPUT_KEY Key;
    node velocity = {1, 0};
    RingBufferPushBack(&snakeBuf, (node){0, 0});

    UINT32 cellSize = 20;
    node food = {RandomU32() % (hRes / cellSize - 1), RandomU32() % (vRes / cellSize - 1)};

    UINT32 *BackBuffer;
    UINTN BufferSize = Gop->Mode->FrameBufferSize;

    gBS->AllocatePool(
        EfiLoaderData,
        BufferSize,
        (VOID **)&BackBuffer);
    UINT32 *fb = BackBuffer;
    UINTN pixels = Gop->Mode->FrameBufferSize / sizeof(UINT32);
    while (1)
    {

        for (UINTN i = 0; i < pixels; i++)
        {
            fb[i] = COLOR_BG;
        }

        SystemTable->ConIn->ReadKeyStroke(
            SystemTable->ConIn,
            &Key);

        if (Key.UnicodeChar == L'q' || Key.UnicodeChar == L'Q')
        {
            break;
        }

        if ((Key.UnicodeChar == L'w' || Key.UnicodeChar == L'W') && velocity.y != 1)
        {
            velocity = (node){0, -1};
        }
        else if ((Key.UnicodeChar == L's' || Key.UnicodeChar == L'S') && velocity.y != -1)
        {
            velocity = (node){0, 1};
        }
        else if ((Key.UnicodeChar == L'a' || Key.UnicodeChar == L'A') && velocity.x != 1)
        {
            velocity = (node){-1, 0};
        }
        else if ((Key.UnicodeChar == L'd' || Key.UnicodeChar == L'D') && velocity.x != -1)
        {
            velocity = (node){1, 0};
        }

        node snakeHead;
        RingBufferPeekFront(&snakeBuf, &snakeHead);

        snakeHead = (node){snakeHead.x + velocity.x, snakeHead.y + velocity.y};

        
        BOOLEAN reset = false;
        
        if (snakeHead.x < 0 || snakeHead.x >= (hRes / cellSize) || snakeHead.y < 0 || snakeHead.y >= (vRes / cellSize))
        {
            reset = true;
        }
        
        UINTN idx = snakeBuf.Head;
        
        for (UINTN i = 0; i < snakeBuf.Size; i++)
        {
            node cell = snakeBuf.Buffer[idx];
            if (cell.x == snakeHead.x && cell.y == snakeHead.y)
            {
                reset = true;
                break;
            }
            idx = (idx + 1) % snakeBuf.Capacity;
        }
        
        if (reset==true)
        {
            RingBufferInit(&snakeBuf, mRingBufStorage, sizeof(mRingBufStorage) / sizeof(node));
            RingBufferPushBack(&snakeBuf, (node){0, 0});
            velocity = (node){1, 0};
            continue;
        }
        
        RingBufferPushFront(&snakeBuf, snakeHead);

        
        if (snakeHead.x == food.x && snakeHead.y == food.y)
        {
            food = (node){RandomU32() % (hRes / cellSize - 1), RandomU32() % (vRes / cellSize - 1)};
        }
        else
        {
            node _;
            RingBufferPopBack(&snakeBuf, &_);
        }

         idx = snakeBuf.Head;

        for (UINTN i = 0; i < snakeBuf.Size; i++)
        {
            node cell = snakeBuf.Buffer[idx];
            DrawRect(BackBuffer, Gop->Mode->Info->PixelsPerScanLine, (cell.x) * cellSize, (cell.y) * cellSize, cellSize, cellSize, SNAKE);
            idx = (idx + 1) % snakeBuf.Capacity;
        }
        DrawRect(BackBuffer, Gop->Mode->Info->PixelsPerScanLine, food.x * cellSize, food.y * cellSize, cellSize, cellSize, FOOD);
        CopyMem(
            (VOID *)Gop->Mode->FrameBufferBase,
            BackBuffer,
            BufferSize);
        gBS->Stall(100 * 1000);
    }
    return EFI_SUCCESS;
}

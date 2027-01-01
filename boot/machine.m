// Uruchamia obraz dysku w Virtualization.framework: UEFI, dysk, sieć przez NAT, losowość i konsola.
#import <Virtualization/Virtualization.h>
#include <net/ethernet.h>
#include <termios.h>
@interface Watch : NSObject <VZVirtualMachineDelegate> @end
@implementation Watch
- (void)guestDidStopVirtualMachine:(VZVirtualMachine *)m { exit(0); }
- (void)virtualMachine:(VZVirtualMachine *)m didStopWithError:(NSError *)e { fprintf(stderr, "machine: %s\n", e.localizedDescription.UTF8String); exit(1); }
@end
int main(int argc, char **argv) { @autoreleasepool {
    if (argc != 2) { fprintf(stderr, "użycie: machine OBRAZ\n"); return 1; }
    NSError *e = nil;
    NSURL *disk = [NSURL fileURLWithPath:@(argv[1])], *vars = [NSURL fileURLWithPath:[@(argv[1]) stringByAppendingString:@".uefi"]];
    VZVirtualMachineConfiguration *c = [[VZVirtualMachineConfiguration alloc] init];
    VZEFIBootLoader *boot = [[VZEFIBootLoader alloc] init];
    boot.variableStore = [[VZEFIVariableStore alloc] initCreatingVariableStoreAtURL:vars options:VZEFIVariableStoreInitializationOptionAllowOverwrite error:&e];
    c.bootLoader = boot; c.platform = [[VZGenericPlatformConfiguration alloc] init]; c.CPUCount = 1; c.memorySize = 1ull << 30;
    VZDiskImageStorageDeviceAttachment *d = [[VZDiskImageStorageDeviceAttachment alloc] initWithURL:disk readOnly:NO error:&e];
    if (!d) { fprintf(stderr, "machine: %s\n", e.localizedDescription.UTF8String); return 1; }
    c.storageDevices = @[[[VZVirtioBlockDeviceConfiguration alloc] initWithAttachment:d]];
    VZVirtioNetworkDeviceConfiguration *n = [[VZVirtioNetworkDeviceConfiguration alloc] init]; n.attachment = [[VZNATNetworkDeviceAttachment alloc] init];
    // Numer karty wynika ze ścieżki obrazu, więc po restarcie maszyna dostaje od macOS ten sam adres.
    u_int64_t h = 14695981039346656037ull;
    for (const char *p = disk.URLByStandardizingPath.path.UTF8String; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211ull;
    struct ether_addr mac = { { 0x52, 0x53, (unsigned char)(h >> 40), (unsigned char)(h >> 48), (unsigned char)(h >> 56), (unsigned char)(h >> 32) } };
    n.MACAddress = [[VZMACAddress alloc] initWithEthernetAddress:mac];
    c.networkDevices = @[n];
    c.entropyDevices = @[[[VZVirtioEntropyDeviceConfiguration alloc] init]];
    VZVirtioConsoleDeviceSerialPortConfiguration *s = [[VZVirtioConsoleDeviceSerialPortConfiguration alloc] init];
    s.attachment = [[VZFileHandleSerialPortAttachment alloc] initWithFileHandleForReading:nil fileHandleForWriting:NSFileHandle.fileHandleWithStandardOutput]; c.serialPorts = @[s];
    if (![c validateWithError:&e]) { fprintf(stderr, "machine: %s\n", e.localizedDescription.UTF8String); return 1; }
    VZVirtualMachine *m = [[VZVirtualMachine alloc] initWithConfiguration:c];
    Watch *w = [Watch new]; m.delegate = w;
    [m startWithCompletionHandler:^(NSError *x) { if (x) { fprintf(stderr, "machine: %s\n", x.localizedDescription.UTF8String); exit(1); } }];
    [NSRunLoop.mainRunLoop run];
} }

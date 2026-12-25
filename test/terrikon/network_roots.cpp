/* Which of the saved folders need the network at start, asked of the real
 * media library: a folder on an absent device has no MRL, and nothing is known
 * about its files here. */
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>

#include <vlc_common.h>
#include <medialibrary/IDeviceLister.h>
#include <medialibrary/IFolder.h>
#include <medialibrary/IMediaLibrary.h>
#include <medialibrary/filesystem/Errors.h>
#include <sqlite3.h>

#include "../../modules/misc/medialibrary/fs/fs.h"

extern "C" const char vlc_module_name[] = "network_roots";

struct MediaLibrary
{
    medialibrary::IMediaLibrary* m_ml;
    bool hasNetworkEntryPoints() const;
};

#include "network_roots_query.inc"

struct NoDevices : medialibrary::IDeviceLister
{
    void refresh() override {}
    bool start( medialibrary::IDeviceListerCb* ) override { return true; }
    void stop() override {}
};

int main( int argc, char** argv )
{
    if ( argc != 2 )
        return 2;
    using Factory = vlc::medialibrary::SDFileSystemFactory;
    const std::string db = std::string( argv[1] ) + "/ml.db";
    medialibrary::SetupConfig cfg;
    cfg.deviceListers = { { "file://", std::make_shared<NoDevices>() },
                          { "smb://", std::make_shared<NoDevices>() } };
    cfg.fsFactories = { std::make_shared<Factory>( nullptr, "file://" ),
                        std::make_shared<Factory>( nullptr, "smb://" ) };
    std::unique_ptr<medialibrary::IMediaLibrary> ml{ NewMediaLibrary(
        db.c_str(), ( std::string( argv[1] ) + "/storage/" ).c_str(), false, &cfg ) };
    if ( ml == nullptr || ml->initialize( nullptr ) !=
                          medialibrary::InitializeResult::Success )
    {
        puts( "FAILED: the library was not opened" );
        return 1;
    }
    ml->setDiscoverNetworkEnabled( true );

    sqlite3* sql;
    if ( sqlite3_open( db.c_str(), &sql ) != SQLITE_OK )
        return 1;
    static const char stick[] = "1,'stick','file://',1,0,0", share[] = "1,'nas','smb://',1,0,1",
                      disk[] = "1,'disk','file://',0,1,0";
    static const struct
    {
        const char *name, *device, *path, *mountpoint;
        bool expected;
    } cases[] = {
        { "local folder", disk, "file:///C:/Films/", nullptr, false },
        { "empty folder on an absent drive", stick, "Films/", nullptr, false },
        { "empty root of an absent drive", stick, "", nullptr, false },
        { "empty folder on an absent share", share, "Films/", nullptr, true },
        { "absent share with a known address", share, "Films/", "smb://nas/", true },
    };
    int failed = 0;
    auto run = [&]( const std::string& request ) {
        char* error = nullptr;
        if ( sqlite3_exec( sql, request.c_str(), nullptr, nullptr, &error ) == SQLITE_OK )
            return;
        printf( "FAILED: %s\n", error );
        sqlite3_free( error );
        failed = 1;
    };
    auto check = [&]( const char* name, bool expected ) {
        const bool found = MediaLibrary{ ml.get() }.hasNetworkEntryPoints();
        printf( "%s: %s\n", name, found == expected ? "ok" : "FAILED" );
        failed |= found != expected;
    };
    auto add = [&]( const std::string& id, const std::string& device,
                    const std::string& path ) {
        run( "INSERT INTO Device(id_device,uuid,scheme,is_removable,is_present,"
             "is_network,last_seen) VALUES(" + id + device.substr( 1 ) + ",1)" );
        run( "INSERT INTO Folder(path,name,device_id,is_removable,is_public) SELECT '" + path
             + "','',id_device,is_removable,0 FROM Device WHERE id_device=" + id );
    };
    auto clear = [&] { run( "DELETE FROM Folder; DELETE FROM DeviceMountpoint;"
                            "DELETE FROM Device" ); };

    clear();
    check( "no folder", false );
    for ( const auto& c : cases )
    {
        add( "1", c.device, c.path );
        if ( c.mountpoint != nullptr )
            run( std::string( "INSERT INTO DeviceMountpoint VALUES(1,'" )
                 + c.mountpoint + "',1)" );
        check( c.name, c.expected );
        clear();
    }
    add( "1", stick, "Films/" );
    add( "2", share, "Films/" );
    check( "absent drive, then absent share", true );
    ml->setDiscoverNetworkEnabled( false );
    check( "absent share, network discovery off", false );
    sqlite3_close( sql );
    return failed;
}

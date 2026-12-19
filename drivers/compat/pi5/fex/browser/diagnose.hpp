#pragma once
#include <X11/Xlib-xcb.h>
#include <xcb/dri3.h>
#include <cstdlib>
#include <unistd.h>

// Look only at our own completed pbuffer. Never map or keep an export.
static bool inspect_surface(Display* d,GLXPbuffer pb) {
    GLint view[4]{},clip[4]{};
    glGetIntegerv(GL_VIEWPORT,view);
    glGetIntegerv(GL_SCISSOR_BOX,clip);
    GLenum err=glGetError();
    printf("initial_view=%d,%d,%d,%d scissor=%d,%d,%d,%d error=%u\n",
        view[0],view[1],view[2],view[3],clip[0],clip[1],clip[2],clip[3],err);
    bool sized=!err && view[2]==1 && view[3]==1 && clip[2]==1 && clip[3]==1;
    XSync(d,False);
    auto c=XGetXCBConnection(d);
    if(!c || xcb_connection_has_error(c))return false;
    auto ext=xcb_get_extension_data(c,&xcb_dri3_id);
    if(!ext||!ext->present){puts("dri3=absent");return sized;}
    xcb_generic_error_t* e=nullptr;
    auto v=xcb_dri3_query_version_reply(c,xcb_dri3_query_version(c,1,2),&e);
    if(!v){printf("dri3_query_error=%u\n",e?e->error_code:0);free(e);return false;}
    printf("dri3=%u.%u\n",v->major_version,v->minor_version);
    bool multi=v->major_version==1 && v->minor_version>=2;
    free(v);
    auto geom=xcb_get_geometry_reply(c,xcb_get_geometry(c,pb),&e);
    if(!geom){printf("geometry_error=%u\n",e?e->error_code:0);free(e);return false;}
    printf("x_pixmap=%ux%u depth=%u\n",geom->width,geom->height,geom->depth);
    sized &= geom->width==1 && geom->height==1;
    free(geom);
    if(!multi){puts("multi_export=unavailable");return sized;}
    auto r=xcb_dri3_buffers_from_pixmap_reply(c,xcb_dri3_buffers_from_pixmap(c,pb),&e);
    if(!r){
        printf("export_error=%u major=%u minor=%u\n",e?e->error_code:0,e?e->major_code:0,e?e->minor_code:0);
        free(e);return false;
    }
    auto fds=xcb_dri3_buffers_from_pixmap_reply_fds(c,r);
    printf("export=%ux%u depth=%u bpp=%u planes=%u modifier=%llx\n",
        r->width,r->height,r->depth,r->bpp,r->nfd,(unsigned long long)r->modifier);
    bool ok=sized && r->width==1 && r->height==1 && r->nfd>0 && r->nfd<=4 && fds;
    if(fds)for(int i=0;i<r->nfd;++i)if(close(fds[i]))ok=false;
    free(r);
    return ok;
}

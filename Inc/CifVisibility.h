#ifndef CIF_VISIBILITY_H
#define CIF_VISIBILITY_H

// Replay only. Entries point into the completed frame packet and are
// discarded on a depth reset. No visibility information survives a frame.
struct FCifVisibility
{
        DWORD Mode, Compare, Src, Dst, Op, Enabled;
        const C3D_VTCF* Cover[4];
        float Far[4];
        int Count, Next;
        unsigned Tested, Hidden, Empty;

        void Reset()
        {
                Mode=Compare=Src=Dst=Op=Enabled=0xffffffffUL;
                Count=Next=0;
        }
        void Start()
        {
                Reset();
                Tested=Hidden=Empty=0;
        }
        void State( int Kind, DWORD Value )
        {
                switch( Kind )
                {
                case C3D_ERS_Z_MODE: Mode=Value; break;
                case C3D_ERS_Z_CMP_FNC: Compare=Value; break;
                case C3D_ERS_ALPHA_SRC: Src=Value; break;
                case C3D_ERS_ALPHA_DST: Dst=Value; break;
                case C3D_ERS_TMAP_TEXOP: Op=Value; break;
                case C3D_ERS_TMAP_EN: Enabled=Value; break;
                }
        }
        int Opaque() const
        {
                return Mode==C3D_EZMODE_TESTON_WRITEZ && Compare==C3D_EZCMP_LEQUAL &&
                       Src==C3D_EASRC_ONE && Dst==C3D_EADST_ZERO &&
                       Op==C3D_ETEXOP_NONE && Enabled==1;
        }
        static float Abs( float A ) { return A<0 ? -A : A; }

        // Pixel centres are half-integral. Leave more than a quarter
        // pixel on both sides for Rage Pro vertex coordinate snapping.
        static int Between( float A, float B, float C )
        {
                if( !(Abs(A-B)<0.375f && Abs(A-C)<0.375f && A>=0 && A<=2048) ) return 0;
                float I=(float)(int)(A+0.5f);
                return Abs(A-I)<0.1875f && Abs(B-I)<0.1875f && Abs(C-I)<0.1875f;
        }

        // Each edge must contain all three corners with two pixels to
        // spare. This rejects shared edges, partial overlaps and ties.
        static int Inside( const C3D_VTCF* T, const C3D_VTCF* V )
        {
                float Sign=(T[1].x-T[0].x)*(T[2].y-T[0].y) >
                           (T[1].y-T[0].y)*(T[2].x-T[0].x) ? 1.f : -1.f;
                for( int e=0;e<3;e++ )
                {
                        const C3D_VTCF& A=T[e];
                        const C3D_VTCF& B=T[e==2 ? 0 : e+1];
                        float X=(A.y-B.y)*Sign, Y=(B.x-A.x)*Sign;
                        float Guard=2.f*(Abs(X)+Abs(Y));
                        for( int j=0;j<3;j++ )
                                if( !(X*(V[j].x-A.x)+Y*(V[j].y-A.y)>Guard) ) return 0;
                }
                return 1;
        }
        DWORD Filter( C3D_VTCF* V, DWORD N, void** List )
        {
                DWORD Used=0;
                Tested+=N/3;
                for( DWORD i=0;i<N;i+=3,V+=3 )
                {
                        const C3D_VTCF& A=V[0];
                        const C3D_VTCF& B=V[1];
                        const C3D_VTCF& C=V[2];
                        if( Between(A.x,B.x,C.x) || Between(A.y,B.y,C.y) )
                        {
                                Empty++;
                                continue;
                        }
                        int k;
                        for( k=0;k<Count;k++ )
                                if( A.z>Far[k] && B.z>Far[k] && C.z>Far[k] && Inside(Cover[k],V) ) break;
                        if( k<Count )
                        {
                                Hidden++;
                                continue;
                        }
                        List[Used++]=V;
                        List[Used++]=V+1;
                        List[Used++]=V+2;
                        // Only large, well-conditioned opaque triangles
                        // can become occluders. Depth is in 16-bit units.
                        float X=B.x-A.x, Y=B.y-A.y, U=C.x-A.x, W=C.y-A.y;
                        float Area=Abs(X*W-Y*U);
                        if( !(Area>8192.f && Area>16.f*(Abs(X)+Abs(Y)+Abs(U)+Abs(W))) ) continue;
                        if( !(A.z>=0 && A.z<65527 && B.z>=0 && B.z<65527 && C.z>=0 && C.z<65527) ) continue;
                        float Z=A.z>B.z ? A.z : B.z;
                        Far[Next]=(Z>C.z ? Z : C.z)+8.f;
                        Cover[Next]=V;
                        Next=(Next+1)&3;
                        if( Count<4 ) Count++;
                }
                return Used;
        }
};
#endif

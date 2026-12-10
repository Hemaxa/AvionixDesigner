package tube_config_pkg;

    typedef enum int {
        TYPE_RECTANGLE = 0,
        TYPE_ROTATIONOBJECT = 1,
        TYPE_STATICGROUP = 2,
        TYPE_RECTANGLEa = 3,
        TYPE_DASHLINE = 4,
        TYPE_AVIAHORIZONT = 5,
        TYPE_SPEEDSCALE = 6,
        TYPE_SYMBOLs = 7,
        TYPE_PITCH_SCALE = 8,
        TYPE_ROLL_SCALE = 9,
        TYPE_ENGINE_SCALE = 10,
        TYPE_COMPASS_SCALE = 11
    } stage_type_t;

    localparam int N_STAGES = 12;
    localparam int PARAM_ARRAY_SIZE = 200;

    localparam stage_type_t STAGE_TYPE [0:N_STAGES-1] = '{
        TYPE_RECTANGLE, // sec0000
        TYPE_ROTATIONOBJECT, // sec0001
        TYPE_SYMBOLs, // sec0002
        TYPE_RECTANGLE, // sec0003
        TYPE_ROTATIONOBJECT, // sec0004
        TYPE_SYMBOLs, // sec0005
        TYPE_RECTANGLE, // sec0006
        TYPE_ROTATIONOBJECT, // sec0007
        TYPE_SYMBOLs, // sec0008
        TYPE_RECTANGLE, // sec0009
        TYPE_ROTATIONOBJECT, // sec0010
        TYPE_SYMBOLs // sec0011
    };

    localparam int STAGE_PARAM_COUNT [0:N_STAGES-1] = '{
        1, // sec0000
        1, // sec0001
        15, // sec0002
        1, // sec0003
        1, // sec0004
        15, // sec0005
        1, // sec0006
        1, // sec0007
        15, // sec0008
        1, // sec0009
        1, // sec0010
        15 // sec0011
    };

    localparam int STAGE_RAMID [0:N_STAGES-1] = '{
        0, // sec0000
        0, // sec0001
        1, // sec0002
        0, // sec0003
        2, // sec0004
        1, // sec0005
        0, // sec0006
        3, // sec0007
        1, // sec0008
        0, // sec0009
        4, // sec0010
        1 // sec0011
    };

endpackage

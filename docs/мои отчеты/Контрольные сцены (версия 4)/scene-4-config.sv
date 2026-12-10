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

    localparam int N_STAGES = 6;
    localparam int PARAM_ARRAY_SIZE = 200;

    localparam stage_type_t STAGE_TYPE [0:N_STAGES-1] = '{
        TYPE_RECTANGLE, // sec0000
        TYPE_RECTANGLE, // sec0001
        TYPE_RECTANGLE, // sec0002
        TYPE_RECTANGLE, // sec0003
        TYPE_RECTANGLE, // sec0004
        TYPE_RECTANGLE // sec0005
    };

    localparam int STAGE_PARAM_COUNT [0:N_STAGES-1] = '{
        1, // sec0000
        1, // sec0001
        1, // sec0002
        1, // sec0003
        1, // sec0004
        1 // sec0005
    };

    localparam int STAGE_RAMID [0:N_STAGES-1] = '{
        0, // sec0000
        0, // sec0001
        0, // sec0002
        0, // sec0003
        0, // sec0004
        0 // sec0005
    };

endpackage

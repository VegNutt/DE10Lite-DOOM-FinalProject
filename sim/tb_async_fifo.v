`timescale 1ns/1ps

module tb_async_fifo;
    reg wr_clk = 1'b0;
    reg rd_clk = 1'b0;
    reg wr_reset = 1'b1;
    reg rd_reset = 1'b1;
    reg wr_en = 1'b0;
    reg rd_en = 1'b0;
    reg [7:0] wr_data = 8'b0;
    wire [7:0] rd_data;
    wire wr_full;
    wire rd_empty;
    integer errors = 0;

    always #7 wr_clk = ~wr_clk;
    always #11 rd_clk = ~rd_clk;

    async_fifo #(
        .DATA_WIDTH(8),
        .ADDR_WIDTH(2)
    ) dut (
        .wr_clk(wr_clk),
        .wr_reset(wr_reset),
        .wr_en(wr_en),
        .wr_data(wr_data),
        .wr_full(wr_full),
        .rd_clk(rd_clk),
        .rd_reset(rd_reset),
        .rd_en(rd_en),
        .rd_data(rd_data),
        .rd_empty(rd_empty)
    );

    task put;
        input [7:0] value;
        begin
            while (wr_full)
                @(negedge wr_clk);
            wr_data = value;
            wr_en = 1'b1;
            @(posedge wr_clk);
            @(negedge wr_clk);
            wr_en = 1'b0;
        end
    endtask

    task get;
        input [7:0] expected;
        begin
            while (rd_empty)
                @(negedge rd_clk);
            if (rd_data !== expected) begin
                $display("FAIL read %02x, expected %02x", rd_data, expected);
                errors = errors + 1;
            end
            rd_en = 1'b1;
            @(posedge rd_clk);
            @(negedge rd_clk);
            rd_en = 1'b0;
        end
    endtask

    initial begin
        repeat (3) @(posedge wr_clk);
        wr_reset = 1'b0;
        repeat (3) @(posedge rd_clk);
        rd_reset = 1'b0;

        if (!rd_empty || wr_full) begin
            $display("FAIL reset flags");
            errors = errors + 1;
        end else begin
            $display("ok   reset flags");
        end

        put(8'h11);
        put(8'h22);
        put(8'h33);
        put(8'h44);
        if (!wr_full) begin
            $display("FAIL full flag after four writes");
            errors = errors + 1;
        end else begin
            $display("ok   full flag");
        end

        wr_data = 8'hee;
        wr_en = 1'b1;
        @(posedge wr_clk);
        @(negedge wr_clk);
        wr_en = 1'b0;

        get(8'h11);
        get(8'h22);
        get(8'h33);
        get(8'h44);
        @(negedge rd_clk);
        if (!rd_empty) begin
            $display("FAIL empty flag after four reads");
            errors = errors + 1;
        end else begin
            $display("ok   full write was rejected");
            $display("ok   empty flag");
        end

        put(8'ha0);
        put(8'ha1);
        get(8'ha0);
        put(8'ha2);
        put(8'ha3);
        get(8'ha1);
        get(8'ha2);
        get(8'ha3);
        $display("ok   order survives pointer wrap");

        if (errors == 0)
            $display("PASS tb_async_fifo");
        else
            $display("FAIL tb_async_fifo: %0d error(s)", errors);
        $finish;
    end
endmodule
